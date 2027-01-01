#ifndef CAPTURE_ADAPTER_H
#define CAPTURE_ADAPTER_H

#include <CoreAudio/CoreAudioTypes.h>

#include "capture_context.h"

namespace scribe {
/// Copies the tap's samples from one I/O proc callback into `ctx.ring` as
/// interleaved floats. Each callback is written whole or not at all.
/// A full ring increments `ctx.overruns` and unexpected input increments
/// `ctx.malformed.
void capture_write_input(capture_context &ctx, const AudioBufferList *in);
} // end namespace scribe

#endif // CAPTURE_ADAPTER_H
