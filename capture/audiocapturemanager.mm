#import "audiocapturemanager.h"
#import "capturecontext.h"
#import "logutil.h"
#import <AudioToolbox/AudioToolbox.h>
#import <CoreAudio/CoreAudio.h>

#include <CoreAudio/AudioHardwareTapping.h>
#include <CoreAudio/CATapDescription.h>

#include <memory>
#include <vector>

// Constants for audio format
static const UInt32 kPreferredBufferSize =
    4096; // Added preferred buffer size (samples)
static const UInt32 kBaseDrainBufferSize = 8192;

// Constants for device monitoring
static const UInt32 kDeviceChangeScope = kAudioObjectPropertyScopeGlobal;
static const UInt32 kDeviceChangeElement = kAudioObjectPropertyElementMain;
static const UInt64 kDrainTimerInterval = 50 * NSEC_PER_MSEC;
static const UInt64 kDrainTimerLeeway = 10 * NSEC_PER_MSEC;

@interface AudioCaptureManager () {
}
@end

@implementation AudioCaptureManager {
  // Permission handling
  void *_tccHandle;
  TCCPreflightFuncType _preflightFunc;
  TCCRequestFuncType _requestFunc;

  // Audio device properties
  AudioDeviceID _aggregateDeviceID;
  AudioDeviceIOProcID _deviceProcID;
  AudioStreamBasicDescription _sourceFormat;
  AudioObjectPropertyListenerBlock _deviceChangeListener;

  // Audio tap properties
  NSUUID *_tapUID;
  AudioObjectID _tapObjectID;

  // Dispatch handling
  dispatch_queue_t _audioQueue;
  dispatch_queue_t _drainQueue; // Serial queue read by timer only
  dispatch_source_t _drainTimer;
  std::unique_ptr<capture_context> _ctx;
  std::vector<float> _drainBuffer;

  // Callback for target audio format configuration
  void (^_audioFormatCallback)(Float64, UInt32);

  // Callback for audio data
  void (^_audioDataCallback)(NSData *audioData);
}

#pragma mark - Singleton

static AudioCaptureManager *sharedInstance = nil;

+ (instancetype)sharedInstance {
  static dispatch_once_t onceToken;
  dispatch_once(&onceToken, ^{
    scribe_log("AudioCaptureManager", "Creating singleton instance");
    sharedInstance = [[self alloc] init];
  });
  return sharedInstance;
}

- (instancetype)init {
  self = [super init];
  if (self) {
    [self initializeTCCFramework];

    // Initialize audio properties
    _audioQueue = dispatch_queue_create("audio-capture-manager-queue",
                                        DISPATCH_QUEUE_SERIAL);
    _drainQueue = dispatch_queue_create("audio-capture-drain-queue",
                                        DISPATCH_QUEUE_SERIAL);
    // _drainTimer is created by startDrainTimer and released by
    // stopDrainTimer, so it exists only while capturing.
    _drainTimer = NULL;

    _aggregateDeviceID = kAudioDeviceUnknown;
    _deviceProcID = NULL;
    _ctx = std::make_unique<capture_context>();
    _ctx->ring = std::make_unique<capture_context::ring_type>();

    if ([self checkTCCPermission:@"kTCCServiceAudioCapture"] == 0) {
      NSError *error = nil;
      if (![self setupAudioTapIfNeeded:&error]) {
        scribe_log("AudioCaptureManager",
                   std::string("Failed to setup audio tap: ") +
                       std::string([error.localizedDescription UTF8String]),
                   OS_LOG_TYPE_ERROR);
      }
      if (![self setupAggregateDeviceIfNeeded:&error]) {
        scribe_log("AudioCaptureManager",
                   std::string("Failed to setup aggregate device: ") +
                       std::string([error.localizedDescription UTF8String]),
                   OS_LOG_TYPE_ERROR);
      }
      [self startDeviceMonitoring];
    }
  }

  return self;
}

- (void)dealloc {
  scribe_log("AudioCaptureManager", "Deallocating");
  [self stopDeviceMonitoring];
  [self destroyAudioResources];

  [_audioFormatCallback release];
  _audioFormatCallback = nil;
  [_audioDataCallback release];
  _audioDataCallback = nil;

  dispatch_release(_drainQueue);

  if (_tccHandle) {
    scribe_log("AudioCaptureManager", "Closing TCC framework handle");
    dlclose(_tccHandle);
  }
  [super dealloc];
}

#pragma mark - Audio Control Methods

- (BOOL)startCapture:(NSError **)error {
  if (_ctx->capturing.load(std::memory_order_acquire)) {
    return YES;
  }

  scribe_log("AudioCaptureManager", "Starting audio capture");

  auto permission = [self getPermission];
  if (permission != PermissionStatus::PermissionStatusAuthorized) {
    if (error) {
      *error = [NSError
          errorWithDomain:@"audio-capture-manager"
                     code:permission
                 userInfo:@{
                   NSLocalizedDescriptionKey :
                       @"Audio capture permission has not been granted",
                   @"ErrorLocation" : @"getPermission"
                 }];
    }
    return NO;
  }

  // Set up audio tap and aggregate device if needed
  if (![self setupAudioTapIfNeeded:error]) {
    return NO;
  }

  if (![self setupAggregateDeviceIfNeeded:error]) {
    return NO;
  }

  // Log device IDs for debugging
  scribe_log("AudioCaptureManager", "Using aggregate device ID: " +
                                        std::to_string(_aggregateDeviceID));
  scribe_log("AudioCaptureManager",
             "Tap object ID: " + std::to_string(_tapObjectID));

  _ctx->channels = _sourceFormat.mChannelsPerFrame;
  _ctx->interleaved =
      !(_sourceFormat.mFormatFlags & kAudioFormatFlagIsNonInterleaved);
  _ctx->capturing.store(true, std::memory_order_release);
  _ctx->overruns.store(0, std::memory_order_release);
  _ctx->malformed.store(0, std::memory_order_release);

  // Set up IO proc for the aggregate device instead of tap
  OSStatus status = AudioDeviceCreateIOProcID(
      _aggregateDeviceID, HandleAudioDeviceIOProc, _ctx.get(), &_deviceProcID);

  if (status != noErr) {
    _ctx->capturing.store(false, std::memory_order_release);
    if (error) {
      NSString *errorDescription = [NSString
          stringWithFormat:
              @"Failed to create IO proc for aggregate device. Status code: "
              @"%d. This typically means there was an issue setting up the "
              @"audio process callback for the device.",
              (int)status];

      *error = [NSError errorWithDomain:@"audio-capture-manager"
                                   code:status
                               userInfo:@{
                                 NSLocalizedDescriptionKey : errorDescription,
                                 @"OSStatus" : @(status),
                                 @"ErrorLocation" : @"AudioDeviceCreateIOProcID"
                               }];
    }

    return NO;
  }

  // Start the IO proc on the aggregate device
  status = AudioDeviceStart(_aggregateDeviceID, _deviceProcID);
  if (status != noErr) {
    _ctx->capturing.store(false, std::memory_order_release);
    AudioDeviceDestroyIOProcID(_aggregateDeviceID, _deviceProcID);
    _deviceProcID = NULL;
    if (error) {
      *error = [NSError
          errorWithDomain:@"audio-capture-manager"
                     code:status
                 userInfo:@{
                   NSLocalizedDescriptionKey : @"Failed to start audio capture"
                 }];
    }
    return NO;
  }

  // Queued on the main thread ahead of any audio data: the drain timer, which
  // delivers audio to the main queue, only starts below, so every data block
  // lands behind this one. The callback is captured instead of self so a
  // pending block never keeps self alive.
  void (^formatCallback)(Float64, UInt32) = _audioFormatCallback;
  if (formatCallback) {
    Float64 sampleRate = _sourceFormat.mSampleRate;
    UInt32 numChannels = _sourceFormat.mChannelsPerFrame;

    dispatch_async(dispatch_get_main_queue(), ^{
      formatCallback(sampleRate, numChannels);
    });
  }

  scribe_log("AudioCaptureManager", "Audio capture started successfully");

  [self startDrainTimer];

  return YES;
}

- (BOOL)stopCapture:(NSError **)error {
  if (!_ctx->capturing.load(std::memory_order_acquire)) {
    return YES;
  }

  scribe_log("AudioCaptureManager", "Stopping audio capture");

  // Stop the device first. If this fails, capture is still running, so the
  // drain timer must keep running too.
  if (_deviceProcID != NULL) {
    OSStatus status = AudioDeviceStop(_aggregateDeviceID, _deviceProcID);
    if (status != noErr) {
      if (error) {
        *error = [NSError
            errorWithDomain:@"audio-capture-manager"
                       code:status
                   userInfo:@{
                     NSLocalizedDescriptionKey : @"Failed to stop audio capture"
                   }];
      }
      return NO;
    }
  }

  // AudioDeviceStop has returned, so the I/O proc will not write again. Only
  // now can the final drain empty the ring: draining earlier would leave the
  // last callback in it, to be delivered at the start of the next recording.
  _ctx->capturing.store(false, std::memory_order_release);
  [self stopDrainTimer];

  if (_deviceProcID != NULL) {
    OSStatus status =
        AudioDeviceDestroyIOProcID(_aggregateDeviceID, _deviceProcID);
    if (status != noErr) {
      if (error) {
        *error = [NSError
            errorWithDomain:@"audio-capture-manager"
                       code:status
                   userInfo:@{
                     NSLocalizedDescriptionKey : @"Failed to destroy IO proc"
                   }];
      }
      return NO;
    }
    _deviceProcID = NULL;
  }

  scribe_log("AudioCaptureManager", "Audio capture stopped successfully");

  return YES;
}

#pragma mark - Audio Callbacks

- (void)setAudioFormatCallback:(void (^)(Float64 sampleRate,
                                         UInt32 numChannels))callback {
  void (^previousCallback)(Float64, UInt32) = _audioFormatCallback;
  _audioFormatCallback = [callback copy];
  [previousCallback release];
}

- (void)setAudioDataCallback:(void (^)(NSData *audioData))callback {
  void (^previousCallback)(NSData *) = _audioDataCallback;
  _audioDataCallback = [callback copy];
  [previousCallback release];
}

static OSStatus HandleAudioDeviceIOProc(AudioDeviceID, const AudioTimeStamp *,
                                        const AudioBufferList *in,
                                        const AudioTimeStamp *,
                                        AudioBufferList *,
                                        const AudioTimeStamp *, void *client) {
  // The HAL ignores the return value (AudioHardware.h: "should always be 0").
  // Failures are reported through the counters in the context.
  capture_write_input(*static_cast<capture_context *>(client), in);
  return noErr;
}

- (void)startDrainTimer {
  _drainBuffer.assign(kBaseDrainBufferSize * _ctx->channels, 0.0f);

  _drainTimer =
      dispatch_source_create(DISPATCH_SOURCE_TYPE_TIMER, 0, 0, _drainQueue);
  dispatch_source_set_timer(_drainTimer, DISPATCH_TIME_NOW, kDrainTimerInterval,
                            kDrainTimerLeeway);
  dispatch_source_set_event_handler(_drainTimer, ^{
    [self drainAudio];
  });

  dispatch_activate(_drainTimer);
}

- (void)stopDrainTimer {
  if (!_drainTimer) {
    return;
  }

  dispatch_source_cancel(_drainTimer);
  dispatch_release(_drainTimer);
  _drainTimer = NULL;

  // Runs after any handler still in progress and picks up whatever the I/O
  // proc wrote before AudioDeviceStop returned.
  dispatch_sync(_drainQueue, ^{
    [self drainAudio];
  });
}

// Not in the public header; the tests use it to check that stopCapture:
// leaves nothing behind for the next recording.
- (BOOL)ringIsEmpty {
  return _ctx->ring->finished_reading();
}

- (void)drainAudio {
  @autoreleasepool {
    std::size_t n;
    while ((n = _ctx->ring->read(_drainBuffer.data(), _drainBuffer.size())) >
           0) {
      // Copy now: the next read overwrites _drainBuffer.
      NSData *audioData = [[NSData alloc] initWithBytes:_drainBuffer.data()
                                                 length:n * sizeof(float)];
      dispatch_async(dispatch_get_main_queue(), ^{
        if (_audioDataCallback) {
          _audioDataCallback(audioData);
        }
      });
      [audioData release];
    }
  }
}

#pragma mark - Audio Setup Methods

- (CATapDescription *)tapDescription {
  CATapDescription *desc = [[[CATapDescription alloc]
      initStereoGlobalTapButExcludeProcesses:@[]] autorelease];
  desc.privateTap = true;
  desc.muteBehavior = CATapUnmuted;
  return desc;
}

- (BOOL)setupAudioTapIfNeeded:(NSError **)error {
  if (_tapUID != NULL) {
    return YES;
  }

  scribe_log("AudioCaptureManager", "Setting up audio tap");

  CATapDescription *desc = [self tapDescription];

  // Create a unique tap UID
  _tapUID = [NSUUID UUID];

  desc.name = [NSString stringWithFormat:@"audiorec-tap-%@", _tapUID];
  desc.UUID = _tapUID;

  _tapObjectID = kAudioObjectUnknown;
  OSStatus ret = AudioHardwareCreateProcessTap(desc, &_tapObjectID);

  if (ret != kAudioHardwareNoError) {
    if (error) {
      *error = [NSError
          errorWithDomain:@"audio-capture-manager"
                     code:ret
                 userInfo:@{
                   NSLocalizedDescriptionKey : @"Failed to create audio tap"
                 }];
    }
    return NO;
  }

  AudioObjectPropertyAddress tapFormatAddress = {
      .mSelector = kAudioTapPropertyFormat,
      .mScope = kAudioObjectPropertyScopeGlobal,
      .mElement = kAudioObjectPropertyElementMain};

  AudioStreamBasicDescription tapFormat = {};
  UInt32 tapFormatSize = sizeof(tapFormat);
  ret = AudioObjectGetPropertyData(_tapObjectID, &tapFormatAddress, 0, NULL,
                                   &tapFormatSize, &tapFormat);
  if (ret != noErr) {
    AudioHardwareDestroyProcessTap(_tapObjectID);
    _tapObjectID = kAudioObjectUnknown;
    _tapUID = NULL;
    if (error) {
      *error = [NSError
          errorWithDomain:@"audio-capture-manager"
                     code:ret
                 userInfo:@{
                   NSLocalizedDescriptionKey : @"Failed to get audio tap format"
                 }];
    }
    return NO;
  }

  _sourceFormat = tapFormat;
  scribe_log("AudioCaptureManager",
             "Tap format: " + std::to_string(tapFormat.mSampleRate) + " Hz, " +
                 std::to_string(tapFormat.mChannelsPerFrame) + " channels, " +
                 ((tapFormat.mFormatFlags & kAudioFormatFlagIsNonInterleaved)
                      ? "non-interleaved"
                      : "interleaved"));

  scribe_log("AudioCaptureManager", "Audio tap setup successfully");

  return YES;
}

#pragma mark - Aggregate Device Setup

- (BOOL)setupAggregateDeviceIfNeeded:(NSError **)error {
  if (_aggregateDeviceID != kAudioDeviceUnknown) {
    return YES;
  }

  scribe_log("AudioCaptureManager", "Setting up aggregate device");

  // Get default output device
  AudioDeviceID outputDeviceID;
  UInt32 propertySize = sizeof(AudioDeviceID);
  AudioObjectPropertyAddress propertyAddress = {
      .mSelector = kAudioHardwarePropertyDefaultOutputDevice,
      .mScope = kAudioObjectPropertyScopeGlobal,
      .mElement = kAudioObjectPropertyElementMain};

  // Get default output device
  OSStatus status =
      AudioObjectGetPropertyData(kAudioObjectSystemObject, &propertyAddress, 0,
                                 NULL, &propertySize, &outputDeviceID);

  if (status != noErr) {
    if (error) {
      *error = [NSError errorWithDomain:@"audio-capture-manager"
                                   code:status
                               userInfo:@{
                                 NSLocalizedDescriptionKey :
                                     @"Failed to get default output device"
                               }];
    }
    return NO;
  }

  scribe_log("AudioCaptureManager",
             "Got output device ID: " + std::to_string(outputDeviceID));

  // Get device UIDs
  CFStringRef outputUID;
  AudioObjectPropertyAddress uidPropertyAddress = {
      .mSelector = kAudioDevicePropertyDeviceUID,
      .mScope = kAudioObjectPropertyScopeGlobal,
      .mElement = kAudioObjectPropertyElementMain};

  UInt32 dataSize = sizeof(CFStringRef);
  status = AudioObjectGetPropertyData(outputDeviceID, &uidPropertyAddress, 0,
                                      NULL, &dataSize, &outputUID);

  if (status != noErr) {
    if (error) {
      *error = [NSError errorWithDomain:@"audio-capture-manager"
                                   code:status
                               userInfo:@{
                                 NSLocalizedDescriptionKey :
                                     @"Failed to get output device UID"
                               }];
    }
    return NO;
  }

  scribe_log("AudioCaptureManager",
             "Got output device UID: " +
                 std::string([(__bridge NSString *)outputUID UTF8String]));

  // Get sample rates for both devices
  Float64 outputSampleRate;
  AudioObjectPropertyAddress sampleRateAddress = {
      .mSelector = kAudioDevicePropertyNominalSampleRate,
      .mScope = kAudioObjectPropertyScopeGlobal,
      .mElement = kAudioObjectPropertyElementMain};

  dataSize = sizeof(Float64);

  status = AudioObjectGetPropertyData(outputDeviceID, &sampleRateAddress, 0,
                                      NULL, &dataSize, &outputSampleRate);

  if (status != noErr) {
    CFRelease(outputUID);
    if (error) {
      *error = [NSError errorWithDomain:@"audio-capture-manager"
                                   code:status
                               userInfo:@{
                                 NSLocalizedDescriptionKey :
                                     @"Failed to get output device sample rate"
                               }];
    }
    return NO;
  }

  scribe_log("AudioCaptureManager",
             "Output device sample rate: " + std::to_string(outputSampleRate));

  NSUUID *aggregateUID = [NSUUID UUID];
  scribe_log("AudioCaptureManager",
             "Created aggregate device UUID: " +
                 std::string([[aggregateUID UUIDString] UTF8String]));

  NSDictionary *description = @{
    @(kAudioAggregateDeviceUIDKey) : [aggregateUID UUIDString],
    @(kAudioAggregateDeviceIsPrivateKey) : @(1),
    @(kAudioAggregateDeviceIsStackedKey) : @(0),
    @(kAudioAggregateDeviceMasterSubDeviceKey) : (__bridge NSString *)outputUID,
    @(kAudioAggregateDeviceSubDeviceListKey) : @[
      @{
        @(kAudioSubDeviceUIDKey) : (__bridge NSString *)outputUID,
        @(kAudioSubDeviceDriftCompensationKey) : @(0),
      },
    ],
    @(kAudioAggregateDeviceTapListKey) : @[
      @{
        @(kAudioSubTapDriftCompensationKey) : @(1),
        @(kAudioSubTapUIDKey) : [_tapUID UUIDString],
      },
    ],
  };

  // Create the aggregate device
  AudioDeviceID aggregateDeviceID;
  status = AudioHardwareCreateAggregateDevice(
      (__bridge CFDictionaryRef)description, &aggregateDeviceID);

  CFRelease(outputUID);

  if (status != noErr) {
    if (error) {
      *error = [NSError errorWithDomain:@"audio-capture-manager"
                                   code:status
                               userInfo:@{
                                 NSLocalizedDescriptionKey :
                                     @"Failed to create aggregate device"
                               }];
    }
    return NO;
  }

  // Configure buffer size for aggregate device
  AudioObjectPropertyAddress bufferSizeAddress = {
      .mSelector = kAudioDevicePropertyBufferFrameSize,
      .mScope = kAudioDevicePropertyScopeInput,
      .mElement = kAudioObjectPropertyElementMain};

  UInt32 bufferSize = kPreferredBufferSize;
  status = AudioObjectSetPropertyData(aggregateDeviceID, &bufferSizeAddress, 0,
                                      NULL, sizeof(UInt32), &bufferSize);

  if (status == noErr) {
    scribe_log("AudioCaptureManager", "Set aggregate device buffer size to: " +
                                          std::to_string(bufferSize));
  } else {
    scribe_log(
        "AudioCaptureManager",
        "Failed to set aggregate device buffer size, continuing with default",
        OS_LOG_TYPE_ERROR);
  }

  // Get and log aggregate device info
  Float64 aggregateSampleRate;
  status = AudioObjectGetPropertyData(aggregateDeviceID, &sampleRateAddress, 0,
                                      NULL, &dataSize, &aggregateSampleRate);

  if (status == noErr) {
    scribe_log("AudioCaptureManager",
               "Created aggregate device with ID: " +
                   std::to_string(aggregateDeviceID) +
                   ", sample rate: " + std::to_string(aggregateSampleRate));

    // Get format description
    AudioStreamBasicDescription format;
    UInt32 formatSize = sizeof(AudioStreamBasicDescription);
    AudioObjectPropertyAddress formatAddress = {
        .mSelector = kAudioDevicePropertyStreamFormat,
        .mScope = kAudioDevicePropertyScopeInput,
        .mElement = kAudioObjectPropertyElementMain};

    status = AudioObjectGetPropertyData(aggregateDeviceID, &formatAddress, 0,
                                        NULL, &formatSize, &format);

    if (status == noErr) {
      scribe_log("AudioCaptureManager", "Aggregate device format details:");
      scribe_log("AudioCaptureManager",
                 "- Sample rate: " + std::to_string(format.mSampleRate));
      scribe_log("AudioCaptureManager",
                 "- Format ID: " + std::to_string(format.mFormatID));
      scribe_log("AudioCaptureManager",
                 "- Format flags: " + std::to_string(format.mFormatFlags));
      scribe_log("AudioCaptureManager",
                 "- Bytes per packet: " +
                     std::to_string(format.mBytesPerPacket));
      scribe_log("AudioCaptureManager",
                 "- Frames per packet: " +
                     std::to_string(format.mFramesPerPacket));
      scribe_log("AudioCaptureManager",
                 "- Bytes per frame: " + std::to_string(format.mBytesPerFrame));
      scribe_log("AudioCaptureManager",
                 "- Channels per frame: " +
                     std::to_string(format.mChannelsPerFrame));
      scribe_log("AudioCaptureManager",
                 "- Bits per channel: " +
                     std::to_string(format.mBitsPerChannel));
      bool isInterleaved =
          !(format.mFormatFlags & kAudioFormatFlagIsNonInterleaved);
      scribe_log("AudioCaptureManager",
                 "- Is interleaved: " +
                     std::string(isInterleaved ? "yes" : "no"));
    }
  }

  _aggregateDeviceID = aggregateDeviceID;
  scribe_log("AudioCaptureManager", "Aggregate device setup successfully");

  return YES;
}

#pragma mark - Device Monitoring

- (void)startDeviceMonitoring {
  scribe_log("AudioCaptureManager", "Starting device monitoring");

  // Set up device change listener for both input and output devices
  AudioObjectPropertyAddress propertyAddress = {
      .mSelector = kAudioHardwarePropertyDefaultInputDevice,
      .mScope = kDeviceChangeScope,
      .mElement = kDeviceChangeElement};

  // Create block for device changes.
  __block AudioCaptureManager *blockSelf = self;
  _deviceChangeListener = [^(UInt32 inNumberAddresses,
                             const AudioObjectPropertyAddress *inAddresses) {
    [blockSelf handleDeviceChange];
  } copy];

  // Add listener for input device changes
  OSStatus status = AudioObjectAddPropertyListenerBlock(
      kAudioObjectSystemObject, &propertyAddress, _audioQueue,
      _deviceChangeListener);

  if (status != noErr) {
    scribe_log("AudioCaptureManager",
               "Failed to add input device change listener", OS_LOG_TYPE_ERROR);
    return;
  }

  // Add listener for output device changes
  propertyAddress.mSelector = kAudioHardwarePropertyDefaultOutputDevice;
  status = AudioObjectAddPropertyListenerBlock(kAudioObjectSystemObject,
                                               &propertyAddress, _audioQueue,
                                               _deviceChangeListener);

  if (status != noErr) {
    scribe_log("AudioCaptureManager",
               "Failed to add output device change listener",
               OS_LOG_TYPE_ERROR);
    return;
  }

  scribe_log("AudioCaptureManager", "Device monitoring started successfully");
}

- (void)handleDeviceChange {
  scribe_log("AudioCaptureManager", "Handling device change");

  // If we're currently capturing, we need to recreate the audio setup
  BOOL wasCapturing = _ctx->capturing.load(std::memory_order_acquire);
  if (wasCapturing) {
    NSError *error = nil;
    [self stopCapture:&error];
    if (error) {
      scribe_log("AudioCaptureManager",
                 std::string("Failed to stop capture after device change: ") +
                     std::string([error.localizedDescription UTF8String]),
                 OS_LOG_TYPE_ERROR);
      return;
    }
  }

  // Destroy and recreate audio resources
  [self destroyAudioResources];

  NSError *error = nil;
  if (![self setupAudioTapIfNeeded:&error]) {
    scribe_log("AudioCaptureManager",
               std::string("Failed to setup audio tap after device change: ") +
                   std::string([error.localizedDescription UTF8String]),
               OS_LOG_TYPE_ERROR);
    return;
  }

  if (![self setupAggregateDeviceIfNeeded:&error]) {
    scribe_log(
        "AudioCaptureManager",
        std::string("Failed to setup aggregate device after device change: ") +
            std::string([error.localizedDescription UTF8String]),
        OS_LOG_TYPE_ERROR);
    return;
  }

  // If we were capturing before, restart capture
  if (wasCapturing) {
    NSError *error = nil;
    [self startCapture:&error];
    if (error) {
      scribe_log("AudioCaptureManager",
                 std::string("Failed to start capture after device change: ") +
                     std::string([error.localizedDescription UTF8String]),
                 OS_LOG_TYPE_ERROR);
      return;
    }
  }

  scribe_log("AudioCaptureManager", "Device change handled successfully");
}

- (void)stopDeviceMonitoring {
  scribe_log("AudioCaptureManager", "Stopping device monitoring");

  if (_deviceChangeListener) {
    // REmove input device listener
    AudioObjectPropertyAddress propertyAddress = {
        .mSelector = kAudioHardwarePropertyDefaultInputDevice,
        .mScope = kDeviceChangeScope,
        .mElement = kDeviceChangeElement};

    AudioObjectRemovePropertyListenerBlock(kAudioObjectSystemObject,
                                           &propertyAddress, _audioQueue,
                                           _deviceChangeListener);

    // Remove output device listener
    propertyAddress.mSelector = kAudioHardwarePropertyDefaultOutputDevice;
    AudioObjectRemovePropertyListenerBlock(kAudioObjectSystemObject,
                                           &propertyAddress, _audioQueue,
                                           _deviceChangeListener);

    [_deviceChangeListener release];
    _deviceChangeListener = nil;
  }

  scribe_log("AudioCaptureManager", "Device monitoring stopped");
}

- (void)destroyAudioResources {
  scribe_log("AudioCaptureManager", "Destroying audio resources");

  if (_deviceProcID && _aggregateDeviceID != kAudioDeviceUnknown) {
    AudioDeviceDestroyIOProcID(_aggregateDeviceID, _deviceProcID);
    _deviceProcID = NULL;
  }

  if (_tapObjectID != 0) {
    AudioHardwareDestroyProcessTap(_tapObjectID);
    _tapObjectID = 0;
  }

  if (_tapUID) {
    _tapUID = NULL;
  }

  if (_aggregateDeviceID != kAudioDeviceUnknown) {
    AudioHardwareDestroyAggregateDevice(_aggregateDeviceID);
    _aggregateDeviceID = kAudioDeviceUnknown;
  }

  scribe_log("AudioCaptureManager", "Audio resources destroyed");
}

#pragma mark - TCC Framework Methods

- (void)initializeTCCFramework {
  scribe_log("AudioCaptureManager", "Initializing TCC framework");

  // Load TCC framework
  NSString *tccPath =
      @"/System/Library/PrivateFrameworks/TCC.framework/Versions/A/TCC";
  _tccHandle = dlopen([tccPath UTF8String], RTLD_NOW);
  if (!_tccHandle) {
    scribe_log("AudioCaptureManager",
               std::string("Failed to load TCC framework: ") +
                   std::string(dlerror()),
               OS_LOG_TYPE_ERROR);
    return;
  }
  scribe_log("AudioCaptureManager", "Successfully loaded TCC framework");

  // Get function pointers
  _preflightFunc =
      (TCCPreflightFuncType)dlsym(_tccHandle, "TCCAccessPreflight");
  _requestFunc = (TCCRequestFuncType)dlsym(_tccHandle, "TCCAccessRequest");

  if (!_preflightFunc || !_requestFunc) {
    scribe_log("AudioCaptureManager",
               std::string("Failed to get TCC function pointers: ") +
                   std::string(dlerror()),
               OS_LOG_TYPE_ERROR);
    dlclose(_tccHandle);
    _tccHandle = NULL;
    return;
  }
  scribe_log("AudioCaptureManager", "Successfully initialized TCC functions");
}

- (int)checkTCCPermission:(NSString *)service {
  scribe_log("AudioCaptureManager", "Checking TCC permission for service: " +
                                        std::string([service UTF8String]));

  if (!_preflightFunc) {
    scribe_log("AudioCaptureManager", "TCC preflight function not available",
               OS_LOG_TYPE_ERROR);
    return PermissionStatusNotDetermined; // Not determined
  }

  auto result = _preflightFunc((__bridge CFStringRef)service, NULL);

  scribe_log("AudioCaptureManager",
             "TCC permission result: " + std::to_string(result));

  return result;
}

- (void)requestTCCPermission:(NSString *)service
                  completion:(void (^)(BOOL granted))completion {
  scribe_log("AudioCaptureManager", "Requesting TCC permission for service: " +
                                        std::string([service UTF8String]));

  if (!_requestFunc) {
    scribe_log("AudioCaptureManager", "TCC request function not available",
               OS_LOG_TYPE_ERROR);
    completion(NO);
    return;
  }

  _requestFunc((__bridge CFStringRef)service, NULL, ^(BOOL granted) {
    scribe_log(
        "AudioCaptureManager",
        "TCC permission request for " + std::string([service UTF8String]) +
            " completed with result: " + (granted ? "granted" : "denied"));
    completion(granted);
  });
}

#pragma mark - Permission Methods

- (PermissionStatus)getPermission {
  scribe_log("AudioCaptureManager", "Getting permission");

  // Check audio recording permission using TCC
  auto audioResult =
      (PermissionStatus)[self checkTCCPermission:@"kTCCServiceAudioCapture"];

  PermissionStatus audioPermissionStatus(audioResult);

  scribe_log("AudioCaptureManager",
             "System audio permission status: " + std::to_string(audioResult));

  return audioPermissionStatus;
}

- (void)requestPermission:(void (^)(PermissionStatus))completion {
  scribe_log("AudioCaptureManager", "Requesting permission");

  [self requestTCCPermission:@"kTCCServiceAudioCapture"
                  completion:^(BOOL granted) {
                    auto status =
                        granted ? PermissionStatus::PermissionStatusAuthorized
                                : PermissionStatus::PermissionStatusDenied;
                    scribe_log("AudioCaptureManager",
                               "System audio permission request completed with "
                               "status: " +
                                   std::to_string(status));
                    completion(status);
                  }];
}

@end
