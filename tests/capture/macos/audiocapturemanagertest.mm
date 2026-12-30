#include <atomic>
#include <chrono>
#include <future>
#include <memory>
#include <vector>

#include <CoreAudio/CATapDescription.h>
#import <Foundation/Foundation.h>
#include <catch2/catch_test_macros.hpp>

#import "audiocapturemanager.h"

namespace {
bool is_valid_status(int status) {
  switch (status) {
  case 0:
  case 1:
  case 2:
    return true;
  default:
    return false;
  }
}

// Incremented by CallbackSentinel's dealloc so tests can observe exactly when
// the block that captured it is released.
std::atomic<int> sentinel_dealloc_count{0};

// Callbacks are delivered with dispatch_async on the main queue, which is
// only serviced while the main run loop runs. The queue is FIFO, so once a
// marker block enqueued here has run, every block queued before it has too.
bool drain_main_queue() {
  auto done = std::make_shared<std::atomic<bool>>(false);
  dispatch_async(dispatch_get_main_queue(), ^{
    done->store(true);
  });

  const auto deadline =
      std::chrono::steady_clock::now() + std::chrono::seconds(5);
  while (!done->load() && std::chrono::steady_clock::now() < deadline) {
    CFRunLoopRunInMode(kCFRunLoopDefaultMode, 0.01, true);
  }

  return done->load();
}

// Runs the main run loop for `seconds`, so main-queue blocks are delivered
// while it waits, as they are in the app.
void run_main_loop_for(double seconds) {
  const auto deadline =
      std::chrono::steady_clock::now() + std::chrono::duration<double>(seconds);
  while (std::chrono::steady_clock::now() < deadline) {
    CFRunLoopRunInMode(kCFRunLoopDefaultMode, 0.01, true);
  }
}
} // namespace

// The tap description and ring state are implementation details, so they are
// not declared in the public header. Redeclaring them here lets the tests
// check them directly.
@interface AudioCaptureManager (Testing)
- (CATapDescription *)tapDescription;
- (BOOL)ringIsEmpty;
@end

// Sentinel whose lifetime tracks the lifetime of the block that captures it.
@interface CallbackSentinel : NSObject
@end

@implementation CallbackSentinel
- (void)dealloc {
  sentinel_dealloc_count.fetch_add(1);
  [super dealloc];
}
@end

TEST_CASE("AudioCaptureManager sharedInstance returns the same singleton",
          "[AudioCaptureManager][sharedInstance]") {
  @autoreleasepool {
    AudioCaptureManager *first = [AudioCaptureManager sharedInstance];
    AudioCaptureManager *second = [AudioCaptureManager sharedInstance];
    REQUIRE(first != nil);
    REQUIRE(first == second);
  }
}

TEST_CASE("AudioCaptureManager starts and stops audio capture correctly",
          "[AudioCaptureManager][start/stopCapture]") {
  @autoreleasepool {
    AudioCaptureManager *manager = [AudioCaptureManager sharedInstance];

    if ([manager checkTCCPermission:@"kTCCServiceAudioCapture"] != 0) {
      SKIP("startCapture requires audio capture permission, which "
           "cannot be granted in a non-interactive environment such as CI.");
    }

    NSError *error = nil;
    BOOL startResult = [manager startCapture:&error];
    REQUIRE(startResult == YES);
    REQUIRE(error == nil);

    BOOL stopResult = [manager stopCapture:&error];
    REQUIRE(stopResult == YES);
    REQUIRE(error == nil);

    stopResult = [manager stopCapture:&error];
    REQUIRE(stopResult == YES);
    REQUIRE(error == nil);
  }
}

TEST_CASE(
    "AudioCaptureManager setupAudioTapIfNeeded succeeds and is idempotent",
    "[AudioCaptureManager][setupAudioTapIfNeeded]") {
  @autoreleasepool {
    AudioCaptureManager *manager = [AudioCaptureManager sharedInstance];

    if ([manager checkTCCPermission:@"kTCCServiceAudioCapture"] != 0) {
      SKIP("setupAudioTapIfNeeded requires audio capture permission, which "
           "cannot be granted in a non-interactive environment such as CI.");
    }

    NSError *firstError = nil;
    BOOL firstResult = [manager setupAudioTapIfNeeded:&firstError];
    REQUIRE(firstResult == YES);
    REQUIRE(firstError == nil);

    NSError *secondError = nil;
    BOOL secondResult = [manager setupAudioTapIfNeeded:&secondError];
    REQUIRE(secondResult == YES);
    REQUIRE(secondError == nil);
  }
}

TEST_CASE("AudioCaptureManager setupAggregateDeviceIfNeeded succeeds and is "
          "idempotent",
          "[AudioCaptureManager][setupAggregateDeviceIfNeeded]") {
  @autoreleasepool {
    AudioCaptureManager *manager = [AudioCaptureManager sharedInstance];

    if ([manager checkTCCPermission:@"kTCCServiceAudioCapture"] != 0) {
      SKIP("setupAggregateDeviceIfNeeded requires audio capture permission, "
           "which "
           "cannot be granted in a non-interactive environment such as CI.");
    }

    NSError *firstError = nil;
    BOOL firstResult = [manager setupAggregateDeviceIfNeeded:&firstError];
    REQUIRE(firstResult == YES);
    REQUIRE(firstError == nil);

    NSError *secondError = nil;
    BOOL secondResult = [manager setupAggregateDeviceIfNeeded:&secondError];
    REQUIRE(secondResult == YES);
    REQUIRE(secondError == nil);
  }
}

TEST_CASE("AudioCaptureManager checkTCCPermission returns a valid status",
          "[AudioCaptureManager][checkTCCPermission]") {
  @autoreleasepool {
    AudioCaptureManager *manager = [AudioCaptureManager sharedInstance];
    auto result = [manager checkTCCPermission:@"kTCCServiceAudioCapture"];
    REQUIRE(is_valid_status(result));
  }
}

TEST_CASE("AudioCaptureManager requestTCCPermission resolves via callback",
          "[AudioCaptureManager][requestTCCPermission]") {
  @autoreleasepool {
    AudioCaptureManager *manager = [AudioCaptureManager sharedInstance];

    // shared_ptr so the promise outlives this scope: on timeout we SKIP and
    // return, but the callback may still fire later (writing to the promise).
    auto promise = std::make_shared<std::promise<BOOL>>();
    auto result_future = promise->get_future();

    [manager requestTCCPermission:@"kTCCServiceAudioCapture"
                       completion:^(BOOL granted) {
                         promise->set_value(granted);
                       }];

    if (result_future.wait_for(std::chrono::seconds(5)) !=
        std::future_status::ready) {
      SKIP("requestTCCPermission did not resolve within the timeout; this "
           "requires an interactive system permission prompt that cannot be "
           "answered in a non-interactive environment such as CI.");
    }

    (void)result_future.get();
    SUCCEED();
  }
}

TEST_CASE("AudioCaptureManager releases the previous audio data callback",
          "[AudioCaptureManager][setAudioDataCallback]") {
  @autoreleasepool {
    AudioCaptureManager *manager = [[AudioCaptureManager alloc] init];
    sentinel_dealloc_count.store(0);

    CallbackSentinel *sentinel = [[CallbackSentinel alloc] init];
    [manager setAudioDataCallback:^(NSData *audioData) {
      (void)audioData;
      (void)sentinel;
    }];

    // Copying the block onto the heap retained the sentinel, so dropping our
    // own reference leaves the installed callback as its only owner.
    [sentinel release];
    REQUIRE(sentinel_dealloc_count.load() == 0);

    // Installing a second callback must release the first one rather than
    // simply overwriting the pointer, which would leak it under manual
    // retain/release.
    [manager setAudioDataCallback:^(NSData *audioData) {
      (void)audioData;
    }];
    REQUIRE(sentinel_dealloc_count.load() == 1);

    [manager release];
  }
}

TEST_CASE("AudioCaptureManager releases its audio data callback on dealloc",
          "[AudioCaptureManager][setAudioDataCallback]") {
  @autoreleasepool {
    AudioCaptureManager *manager = [[AudioCaptureManager alloc] init];
    sentinel_dealloc_count.store(0);

    CallbackSentinel *sentinel = [[CallbackSentinel alloc] init];
    [manager setAudioDataCallback:^(NSData *audioData) {
      (void)audioData;
      (void)sentinel;
    }];
    [sentinel release];
    REQUIRE(sentinel_dealloc_count.load() == 0);

    [manager release];
    REQUIRE(sentinel_dealloc_count.load() == 1);
  }
}

TEST_CASE("AudioCaptureManager taps every process in stereo",
          "[AudioCaptureManager][tapDescription]") {
  @autoreleasepool {
    AudioCaptureManager *manager = [[AudioCaptureManager alloc] init];
    CATapDescription *description = [manager tapDescription];
    REQUIRE(description != nil);

    // "All processes except the excluded list", with nothing excluded. A
    // non-exclusive description with no processes would tap nothing at all.
    REQUIRE([description isExclusive] == YES);
    REQUIRE([[description processes] count] == 0);

    REQUIRE([description isMono] == NO);
    REQUIRE([description isMixdown] == YES);
    REQUIRE([description isPrivate] == YES);
    REQUIRE(description.muteBehavior == CATapUnmuted);

    [manager release];
  }
}

TEST_CASE("AudioCaptureManager reports the tap format before any audio data",
          "[AudioCaptureManager][setAudioFormatCallback]") {
  @autoreleasepool {
    AudioCaptureManager *manager = [[AudioCaptureManager alloc] init];

    if ([manager checkTCCPermission:@"kTCCServiceAudioCapture"] != 0) {
      [manager release];
      SKIP("startCapture requires audio capture permission, which "
           "cannot be granted in a non-interactive environment such as CI.");
    }

    struct capture_events {
      int formatCalls = 0;
      Float64 sampleRate = 0.0;
      UInt32 numChannels = 0;
      int dataBeforeFormat = 0;
    };
    auto events = std::make_shared<capture_events>();

    [manager setAudioFormatCallback:^(Float64 sampleRate, UInt32 numChannels) {
      events->formatCalls++;
      events->sampleRate = sampleRate;
      events->numChannels = numChannels;
    }];
    [manager setAudioDataCallback:^(NSData *audioData) {
      (void)audioData;
      if (events->formatCalls == 0) {
        events->dataBeforeFormat++;
      }
    }];

    NSError *error = nil;
    REQUIRE([manager startCapture:&error] == YES);
    REQUIRE(drain_main_queue());
    REQUIRE([manager stopCapture:&error] == YES);
    REQUIRE(drain_main_queue());

    REQUIRE(events->formatCalls == 1);
    REQUIRE(events->sampleRate > 0.0);
    REQUIRE(events->numChannels > 0);
    REQUIRE(events->dataBeforeFormat == 0);

    [manager setAudioFormatCallback:nil];
    [manager setAudioDataCallback:nil];
    [manager release];
  }
}

TEST_CASE("AudioCaptureManager delivers recorded audio, and each recording "
          "only its own",
          "[AudioCaptureManager][drain]") {
  @autoreleasepool {
    AudioCaptureManager *manager = [[AudioCaptureManager alloc] init];

    if ([manager checkTCCPermission:@"kTCCServiceAudioCapture"] != 0) {
      [manager release];
      SKIP("startCapture requires audio capture permission, which "
           "cannot be granted in a non-interactive environment such as CI.");
    }

    // A recording starts at its format callback; audio is attributed to the
    // most recent one. Audio arriving before any format callback is counted
    // separately.
    struct take {
      UInt32 channels = 0;
      std::size_t samples = 0;
      std::size_t chunks = 0;
      std::size_t partial_frame_chunks = 0;
    };
    struct recording_events {
      std::vector<take> takes;
      std::size_t samples_before_any_format = 0;
    };
    auto events = std::make_shared<recording_events>();

    [manager setAudioFormatCallback:^(Float64 sampleRate, UInt32 numChannels) {
      (void)sampleRate;
      events->takes.push_back(take{.channels = numChannels});
    }];
    [manager setAudioDataCallback:^(NSData *audioData) {
      const std::size_t samples = [audioData length] / sizeof(float);
      if (events->takes.empty()) {
        events->samples_before_any_format += samples;
        return;
      }
      take &current = events->takes.back();
      current.samples += samples;
      current.chunks++;
      if (current.channels == 0 || samples % current.channels != 0) {
        current.partial_frame_chunks++;
      }
    }];

    // Longer than several I/O callbacks (about 85 ms each) and drain ticks
    // (50 ms), so audio flows through the whole pipeline.
    constexpr double take_seconds = 0.5;

    NSError *error = nil;
    REQUIRE([manager startCapture:&error] == YES);
    run_main_loop_for(take_seconds);

    // Audio arrives while recording, not only from the final drain in
    // stopCapture:, so the drain thread is running.
    REQUIRE(events->takes.size() == 1);
    REQUIRE(events->takes[0].samples > 0);

    REQUIRE([manager stopCapture:&error] == YES);

    // The final drain happens inside stopCapture:, after the device stopped,
    // so nothing is left for the next recording.
    REQUIRE([manager ringIsEmpty]);
    REQUIRE(drain_main_queue());

    REQUIRE(events->takes.size() == 1);
    const std::size_t first_take_samples = events->takes[0].samples;

    // Wait before the second take, so anything the first take left behind
    // would have time to show up.
    run_main_loop_for(0.2);
    REQUIRE(events->takes[0].samples == first_take_samples);

    REQUIRE([manager startCapture:&error] == YES);
    run_main_loop_for(take_seconds);
    REQUIRE(events->takes.size() == 2);
    REQUIRE(events->takes[1].samples > 0);
    REQUIRE([manager stopCapture:&error] == YES);
    REQUIRE([manager ringIsEmpty]);
    REQUIRE(drain_main_queue());

    REQUIRE(events->samples_before_any_format == 0);
    REQUIRE(events->takes.size() == 2);

    // Nothing from the first take arrived after it ended.
    REQUIRE(events->takes[0].samples == first_take_samples);

    for (const take &t : events->takes) {
      INFO("channels " << t.channels << ", samples " << t.samples << ", chunks "
                       << t.chunks);
      REQUIRE(t.channels > 0);
      REQUIRE(t.chunks > 0);
      REQUIRE(t.partial_frame_chunks == 0);

      // Silence still arrives as zeros, so a 0.5 s take holds at least a
      // couple of I/O callbacks' worth of frames, and no more than the take
      // could have produced at up to 192 kHz.
      const std::size_t frames = t.samples / t.channels;
      REQUIRE(frames >= static_cast<std::size_t>(2 * 4096));
      REQUIRE(frames <=
              static_cast<std::size_t>(192000 * (take_seconds + 0.5)));
    }

    [manager setAudioFormatCallback:nil];
    [manager setAudioDataCallback:nil];
    [manager release];
  }
}
