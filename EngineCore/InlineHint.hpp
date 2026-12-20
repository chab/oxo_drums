#pragma once

// OXO_ALWAYS_INLINE: for the small per-sample helpers of the voice loop
// (envelope step, playhead taps / advance, sample reads). Left to itself the
// compiler kept them as calls, each returning its state through memory, at
// every sample of every voice. Inlining changes no arithmetic.
#if defined(_MSC_VER) && !defined(__clang__)
#define OXO_ALWAYS_INLINE __forceinline
#else
#define OXO_ALWAYS_INLINE inline __attribute__((always_inline))
#endif
