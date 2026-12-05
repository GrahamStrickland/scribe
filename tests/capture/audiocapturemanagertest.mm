#import "audiocapturemanager.h"
#import <Foundation/Foundation.h>

#include <CoreAudio/CATapDescription.h>

#include <catch2/catch_test_macros.hpp>

#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstring>
#include <future>
#include <memory>
#include <vector>

namespace {
bool is_valid_status(int status) {
  switch (status) {
  case 0:
  case 1:
  case 2:
    return true;
  }
  return false;
}

// Incremented by CallbackSentinel's dealloc so tests can observe exactly when
// the block that captured it is released.
std::atomic<int> sentinel_dealloc_count{0};

// An AudioBufferList with room for `count` buffers. The struct declares a
// single trailing AudioBuffer, so larger lists need their own storage.
class test_buffer_list {
public:
  explicit test_buffer_list(UInt32 count)
      : m_storage(offsetof(AudioBufferList, mBuffers) +
                  count * sizeof(AudioBuffer)) {
    get()->mNumberBuffers = count;
  }

  AudioBufferList *get() {
    return reinterpret_cast<AudioBufferList *>(m_storage.data());
  }

  // Points buffer `index` at `samples`, which must outlive the list's use.
  void set(UInt32 index, std::vector<Float32> &samples, UInt32 channels) {
    AudioBuffer &buffer = get()->mBuffers[index];
    buffer.mNumberChannels = channels;
    buffer.mDataByteSize =
        static_cast<UInt32>(samples.size() * sizeof(Float32));
    buffer.mData = samples.data();
  }

private:
  std::vector<std::byte> m_storage;
};

using captured_chunks = std::vector<std::vector<Float32>>;

// Captured audio is delivered with dispatch_async on the main queue, which is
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
} // namespace

// The capture path and tap description are implementation details, so they are
// not declared in the public header. Redeclaring them here lets the tests
// exercise them directly; the implementations live in audiocapturemanager.mm.
@interface AudioCaptureManager (Testing)
- (void)handleAudioInput:(const AudioBufferList *)bufferList;
- (CATapDescription *)tapDescription;
@end

// Lets tests drive handleAudioInput: with a chosen tap format, without real
// audio hardware or capture permission.
@interface CaptureTestManager : AudioCaptureManager
- (void)setTestChannels:(UInt32)channels interleaved:(BOOL)interleaved;
- (void)setTestCapturing:(BOOL)capturing;
// Installs a data callback that appends every delivered chunk to `chunks`.
- (void)collectAudioDataInto:(std::shared_ptr<captured_chunks>)chunks;
@end

@implementation CaptureTestManager
- (void)setTestChannels:(UInt32)channels interleaved:(BOOL)interleaved {
  AudioStreamBasicDescription format = {};
  format.mSampleRate = 48000.0;
  format.mFormatID = kAudioFormatLinearPCM;
  format.mFormatFlags = kAudioFormatFlagIsFloat | kAudioFormatFlagIsPacked;
  if (!interleaved) {
    format.mFormatFlags |= kAudioFormatFlagIsNonInterleaved;
  }
  format.mChannelsPerFrame = channels;
  format.mBitsPerChannel = 32;
  format.mFramesPerPacket = 1;
  format.mBytesPerFrame =
      static_cast<UInt32>((interleaved ? channels : 1) * sizeof(Float32));
  format.mBytesPerPacket = format.mBytesPerFrame;
  _sourceFormat = format;
}

- (void)setTestCapturing:(BOOL)capturing {
  _isCapturing = capturing;
}

- (void)collectAudioDataInto:(std::shared_ptr<captured_chunks>)chunks {
  [self setAudioDataCallback:^(NSData *audioData) {
    std::vector<Float32> samples([audioData length] / sizeof(Float32));
    if (!samples.empty()) {
      std::memcpy(samples.data(), [audioData bytes],
                  samples.size() * sizeof(Float32));
    }
    chunks->push_back(samples);
  }];
}
@end

namespace {
// Feeds `list` through the capture path and returns what the data callback
// received.
captured_chunks deliver(CaptureTestManager *manager, test_buffer_list &list) {
  auto chunks = std::make_shared<captured_chunks>();
  [manager collectAudioDataInto:chunks];
  [manager handleAudioInput:list.get()];
  REQUIRE(drain_main_queue());
  [manager setAudioDataCallback:nil];
  return *chunks;
}
} // namespace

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

TEST_CASE("AudioCaptureManager delivers the tap buffer, not the device input",
          "[AudioCaptureManager][handleAudioInput]") {
  @autoreleasepool {
    CaptureTestManager *manager = [[CaptureTestManager alloc] init];
    [manager setTestChannels:2 interleaved:YES];
    [manager setTestCapturing:YES];

    // An output device with its own inputs (e.g. an audio interface)
    // contributes a stream ahead of the tap's.
    std::vector<Float32> deviceInput = {9.0f, 9.0f, 9.0f, 9.0f};
    std::vector<Float32> tap = {0.1f, 0.2f, 0.3f, 0.4f};
    test_buffer_list list(2);
    list.set(0, deviceInput, 2);
    list.set(1, tap, 2);

    const captured_chunks chunks = deliver(manager, list);
    REQUIRE(chunks.size() == 1);
    REQUIRE(chunks[0] == tap);

    [manager setTestCapturing:NO];
    [manager release];
  }
}

TEST_CASE("AudioCaptureManager delivers a lone interleaved tap buffer as is",
          "[AudioCaptureManager][handleAudioInput]") {
  @autoreleasepool {
    CaptureTestManager *manager = [[CaptureTestManager alloc] init];
    [manager setTestChannels:2 interleaved:YES];
    [manager setTestCapturing:YES];

    std::vector<Float32> tap = {0.1f, 0.2f, 0.3f, 0.4f, 0.5f, 0.6f};
    test_buffer_list list(1);
    list.set(0, tap, 2);

    const captured_chunks chunks = deliver(manager, list);
    REQUIRE(chunks.size() == 1);
    REQUIRE(chunks[0] == tap);

    [manager setTestCapturing:NO];
    [manager release];
  }
}

TEST_CASE("AudioCaptureManager interleaves a non-interleaved tap",
          "[AudioCaptureManager][handleAudioInput]") {
  @autoreleasepool {
    CaptureTestManager *manager = [[CaptureTestManager alloc] init];
    [manager setTestChannels:2 interleaved:NO];
    [manager setTestCapturing:YES];

    // The tap's per-channel buffers are the last ones in the list.
    std::vector<Float32> deviceInput = {9.0f, 9.0f, 9.0f};
    std::vector<Float32> left = {1.0f, 2.0f, 3.0f};
    std::vector<Float32> right = {4.0f, 5.0f, 6.0f};
    test_buffer_list list(3);
    list.set(0, deviceInput, 1);
    list.set(1, left, 1);
    list.set(2, right, 1);

    const captured_chunks chunks = deliver(manager, list);
    REQUIRE(chunks.size() == 1);
    REQUIRE(chunks[0] ==
            std::vector<Float32>{1.0f, 4.0f, 2.0f, 5.0f, 3.0f, 6.0f});

    [manager setTestCapturing:NO];
    [manager release];
  }
}

TEST_CASE("AudioCaptureManager drops malformed input buffers",
          "[AudioCaptureManager][handleAudioInput]") {
  @autoreleasepool {
    CaptureTestManager *manager = [[CaptureTestManager alloc] init];
    [manager setTestCapturing:YES];

    std::vector<Float32> samples = {1.0f, 2.0f, 3.0f, 4.0f};
    std::vector<Float32> shorter = {1.0f, 2.0f};

    SECTION("null buffer list") {
      [manager setTestChannels:2 interleaved:YES];
      auto chunks = std::make_shared<captured_chunks>();
      [manager collectAudioDataInto:chunks];
      [manager handleAudioInput:NULL];
      REQUIRE(drain_main_queue());
      [manager setAudioDataCallback:nil];
      REQUIRE(chunks->empty());
    }

    SECTION("empty buffer list") {
      [manager setTestChannels:2 interleaved:YES];
      test_buffer_list list(0);
      REQUIRE(deliver(manager, list).empty());
    }

    SECTION("interleaved buffer with no data pointer") {
      [manager setTestChannels:2 interleaved:YES];
      test_buffer_list list(1);
      list.set(0, samples, 2);
      list.get()->mBuffers[0].mData = NULL;
      REQUIRE(deliver(manager, list).empty());
    }

    SECTION("interleaved buffer with no bytes") {
      [manager setTestChannels:2 interleaved:YES];
      test_buffer_list list(1);
      list.set(0, samples, 2);
      list.get()->mBuffers[0].mDataByteSize = 0;
      REQUIRE(deliver(manager, list).empty());
    }

    SECTION("fewer buffers than non-interleaved channels") {
      [manager setTestChannels:2 interleaved:NO];
      test_buffer_list list(1);
      list.set(0, samples, 1);
      REQUIRE(deliver(manager, list).empty());
    }

    SECTION("non-interleaved channels of different lengths") {
      [manager setTestChannels:2 interleaved:NO];
      test_buffer_list list(2);
      list.set(0, samples, 1);
      list.set(1, shorter, 1);
      REQUIRE(deliver(manager, list).empty());
    }

    SECTION("non-interleaved channel with no data pointer") {
      [manager setTestChannels:2 interleaved:NO];
      test_buffer_list list(2);
      list.set(0, samples, 1);
      list.set(1, samples, 1);
      list.get()->mBuffers[1].mData = NULL;
      REQUIRE(deliver(manager, list).empty());
    }

    [manager setTestCapturing:NO];
    [manager release];
  }
}

TEST_CASE("AudioCaptureManager delivers no audio data while not capturing",
          "[AudioCaptureManager][handleAudioInput]") {
  @autoreleasepool {
    CaptureTestManager *manager = [[CaptureTestManager alloc] init];
    [manager setTestChannels:2 interleaved:YES];
    [manager setTestCapturing:NO];

    std::vector<Float32> tap = {0.1f, 0.2f, 0.3f, 0.4f};
    test_buffer_list list(1);
    list.set(0, tap, 2);

    REQUIRE(deliver(manager, list).empty());

    [manager release];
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
