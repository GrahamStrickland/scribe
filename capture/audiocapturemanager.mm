#import "audiocapturemanager.h"
#import "capturecontext.h"
#import "logutil.h"
#import <AudioToolbox/AudioToolbox.h>
#import <CoreAudio/CoreAudio.h>

#include <CoreAudio/AudioHardwareTapping.h>
#include <CoreAudio/CATapDescription.h>

// Constants for audio format
static const UInt32 kPreferredBufferSize =
    4096; // Added preferred buffer size (samples)

// Constants for device monitoring
static const UInt32 kDeviceChangeScope = kAudioObjectPropertyScopeGlobal;
static const UInt32 kDeviceChangeElement = kAudioObjectPropertyElementMain;

@interface AudioCaptureManager () {
}
@end

@implementation AudioCaptureManager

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
    _isCapturing = NO;
    _audioQueue = dispatch_queue_create("audio-capture-manager-queue",
                                        DISPATCH_QUEUE_SERIAL);
    _aggregateDeviceID = kAudioDeviceUnknown;
    _deviceProcID = NULL;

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

  if (_tccHandle) {
    scribe_log("AudioCaptureManager", "Closing TCC framework handle");
    dlclose(_tccHandle);
  }
  [super dealloc];
}

#pragma mark - Audio Control Methods

- (BOOL)startCapture:(NSError **)error {
  if (_isCapturing) {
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

  // Set up IO proc for the aggregate device instead of tap
  OSStatus status =
      AudioDeviceCreateIOProcID(_aggregateDeviceID, HandleAudioDeviceIOProc,
                                (__bridge void *)self, &_deviceProcID);

  if (status != noErr) {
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

  // Queued on the main thread ahead of any audio data, which is only delivered
  // once _isCapturing is set. The callback is captured instead of self so a
  // pending block never keeps self alive.
  void (^formatCallback)(Float64, UInt32) = _audioFormatCallback;
  if (formatCallback) {
    Float64 sampleRate = _sourceFormat.mSampleRate;
    UInt32 numChannels = _sourceFormat.mChannelsPerFrame;

    dispatch_async(dispatch_get_main_queue(), ^{
      formatCallback(sampleRate, numChannels);
    });
  }

  _isCapturing = YES;
  scribe_log("AudioCaptureManager", "Audio capture started successfully");
  return YES;
}

- (BOOL)stopCapture:(NSError **)error {
  if (!_isCapturing) {
    return YES;
  }

  scribe_log("AudioCaptureManager", "Stopping audio capture");

  // Stop and destroy the IO proc on the aggregate device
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

    status = AudioDeviceDestroyIOProcID(_aggregateDeviceID, _deviceProcID);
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

  _isCapturing = NO;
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

static OSStatus HandleAudioDeviceIOProc(AudioDeviceID inDevice,
                                        const AudioTimeStamp *inNow,
                                        const AudioBufferList *inInputData,
                                        const AudioTimeStamp *inInputTime,
                                        AudioBufferList *outOutputData,
                                        const AudioTimeStamp *inOutputTime,
                                        void *inClientData) {
  AudioCaptureManager *audioManager =
      (__bridge AudioCaptureManager *)inClientData;
  [audioManager handleAudioInput:inInputData];
  return noErr;
}

- (void)handleAudioInput:(const AudioBufferList *)bufferList {
  if (!_isCapturing || !_audioDataCallback) {
    return;
  }

  @autoreleasepool {
    // Validate input data
    if (!bufferList || bufferList->mNumberBuffers == 0) {
      scribe_log("AudioCaptureManager", "Invalid buffer list received",
                 OS_LOG_TYPE_ERROR);
      return;
    }

    const UInt32 numBuffers = bufferList->mNumberBuffers;
    const UInt32 numChannels = _sourceFormat.mChannelsPerFrame;
    const BOOL isInterleaved =
        !(_sourceFormat.mFormatFlags & kAudioFormatFlagIsNonInterleaved);

    NSData *audioData = nil;

    if (isInterleaved || numChannels <= 1) {
      // Sub-device input streams (e.g. an audio interface's own inputs) come
      // first and the tap's stream is last.
      const AudioBuffer *buffer = &bufferList->mBuffers[numBuffers - 1];
      if (!buffer->mData || buffer->mDataByteSize == 0) {
        return;
      }
      audioData = [[NSData alloc] initWithBytes:buffer->mData
                                         length:buffer->mDataByteSize];
    } else {
      // Non-interleaved: the tap contributes one mono buffer per channel, and
      // they are the last numChannels buffers in the list.
      if (numBuffers < numChannels) {
        scribe_log("AudioCaptureManager",
                   "Fewer input buffers than tap channels", OS_LOG_TYPE_ERROR);
        return;
      }
      const AudioBuffer *channelBuffers =
          &bufferList->mBuffers[numBuffers - numChannels];
      const UInt32 channelByteSize = channelBuffers[0].mDataByteSize;
      const UInt32 numFrames = channelByteSize / sizeof(Float32);
      if (numFrames == 0) {
        return;
      }

      for (UInt32 channel = 0; channel < numChannels; channel++) {
        if (!channelBuffers[channel].mData ||
            channelBuffers[channel].mDataByteSize != channelByteSize) {
          scribe_log("AudioCaptureManager", "Mismatched tap channel buffers",
                     OS_LOG_TYPE_ERROR);
          return;
        }
      }

      NSMutableData *interleaved = [[NSMutableData alloc]
          initWithLength:numFrames * numChannels * sizeof(Float32)];
      Float32 *output = (Float32 *)interleaved.mutableBytes;
      for (UInt32 channel = 0; channel < numChannels; channel++) {
        const Float32 *input = (const Float32 *)channelBuffers[channel].mData;
        for (UInt32 frame = 0; frame < numFrames; frame++) {
          output[frame * numChannels + channel] = input[frame];
        }
      }
      audioData = interleaved;
    }

    // Send to callback on main thread
    dispatch_async(dispatch_get_main_queue(), ^{
      if (self->_audioDataCallback) {
        self->_audioDataCallback(audioData);
      }
    });
    [audioData release];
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
      kAudioObjectSystemObject, &propertyAddress, self->_audioQueue,
      self->_deviceChangeListener);

  if (status != noErr) {
    scribe_log("AudioCaptureManager",
               "Failed to add input device change listener", OS_LOG_TYPE_ERROR);
    return;
  }

  // Add listener for output device changes
  propertyAddress.mSelector = kAudioHardwarePropertyDefaultOutputDevice;
  status = AudioObjectAddPropertyListenerBlock(
      kAudioObjectSystemObject, &propertyAddress, self->_audioQueue,
      self->_deviceChangeListener);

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
  BOOL wasCapturing = _isCapturing;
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
