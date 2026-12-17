/// audiocapturemanager.h
/// Core audio management and capture functionality for macOS.

#import <dlfcn.h>

#import <AVFoundation/AVFoundation.h>
#import <AudioToolbox/AudioToolbox.h>
#import <CoreAudio/CoreAudio.h>
#import <Foundation/Foundation.h>

typedef NS_ENUM(NSInteger, PermissionStatus) {
  PermissionStatusAuthorized,
  PermissionStatusDenied,
  PermissionStatusNotDetermined,
  PermissionStatusRestricted
};

// TCC function types
typedef int (*TCCPreflightFuncType)(CFStringRef service,
                                    CFDictionaryRef options);
typedef void (*TCCRequestFuncType)(CFStringRef service, CFDictionaryRef options,
                                   void (^completionHandler)(BOOL granted));

/// Provides a high-level interface for capturing audio on macOS.
/// Handles device permissions, audio setup, and streaming audio capture.
@interface AudioCaptureManager : NSObject

/// The singleton instance of `AudioCaptureManager`
///
/// @return The shared `AudioCaptureManager` instance.
+ (instancetype)sharedInstance;

// Audio Control Methods

/// Starts capturing system audio.
/// Requires proper permissions and device setup before starting.
///
/// @param error Pointer to `NSError` object that will be set if an error
/// occurs, most likely from lacking permissions or failure to create audio tap.
///
/// @return `YES` if capture started successfully, `NO` otherwise.
- (BOOL)startCapture:(NSError **)error __attribute__((warn_unused_result));

/// Stops the current audio capture session.
///
/// @param error Pointer to `NSError` object that will be set if an error occurs
/// while stopping the device procedure or stopping audio capture.
///
/// @return `YES` if capture stopped successfully, `NO` otherwise.
- (BOOL)stopCapture:(NSError **)error __attribute__((warn_unused_result));

/// Sets the callback function for configuring the audio engine to
/// capture audio data.
///
/// Thread: main thread only. Invoked on the main thread each time capture
/// starts, before any audio data is delivered.
///
/// @param callback Block that will be called with the sample rate and number
/// of channels of the data delivered to the audio data callback.
- (void)setAudioFormatCallback:(void (^)(Float64 sampleRate,
                                         UInt32 numChannels))callback;

/// Sets the callback function for receiving captured audio data.
///
/// Thread: main queue thread.
///
/// @param callback Block that will be called with captured audio data.
- (void)setAudioDataCallback:(void (^)(NSData *audioData))callback;

// Audio Setup and Management Methods

/// Sets up audio tap if not already configured.
///
/// @param error Pointer to `NSError` object that will be set if an error
/// occurs, most likely from failure to create audio tap or to get its format.
///
/// @return `YES` if startup was successful or already done, `NO` otherwise.
- (BOOL)setupAudioTapIfNeeded:(NSError **)error;

/// Sets up aggregate device if needed for audio capture.
///
/// @param error Pointer to `NSError` object that will be set if an error
/// occurs.
///
/// @return `YES` if setup was successful or already done, `NO` otherwise.
- (BOOL)setupAggregateDeviceIfNeeded:(NSError **)error;

/// Cleans up and releases audio resources.
/// Called internally during deallocation or when stopping capture.
- (void)destroyAudioResources;

/// Starts monitoring for audio device changes.
/// Sets up listeners for device configuration changes.
- (void)startDeviceMonitoring;

/// Stops monitoring for audio device changes.
/// Removes device configuration change listeners.
- (void)stopDeviceMonitoring;

/// Handles changes in audio device configuration.
/// Called automatically when device changes are detected.
- (void)handleDeviceChange;

// Permission Methods

/// Gets current permission status for audio devices.
///
/// @return `PermissionStatus` containing permission status.
- (PermissionStatus)permissionStatus;

/// Requests permission to access system audio.
///
/// @param completion Block called with permission result.
- (void)requestPermission:(void (^)(PermissionStatus))completion;

// Private TCC (Transparency, Consent, and Control) Methods

/// Intializes the TCC framework for permission handling.
/// This is called internally during initialization.
- (void)initializeTCCFramework;

/// Checks current TCC permission status for a service.
///
/// @param service The service identifier to check.
///
/// @return `int` representing the permission status.
- (int)checkTCCPermission:(NSString *)service;

/// Requests TCC permission for a specific service.
///
/// @param service The service identifier to request permission for.
/// @param completion Block called with the grant status.
- (void)requestTCCPermission:(NSString *)service
                  completion:(void (^)(BOOL granted))completion;
@end
