// OpenAL that never gets through its first setup, as OpenAL Soft's PipeWire probe in the Flatpak on FuriOS
// (#29). Preloaded over the real one by tools/td-ui-test.sh: a call on a sound thread never returns, and a call on
// the main thread aborts the program at once, so any OpenAL call the interface makes itself is caught. The test
// checks that every OpenAL function the program imports is here. None of them returns, so their arguments and
// results don't matter.
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>

static void Stuck(const char *name) {
  if (gettid() == getpid()) {
    fprintf(stderr, "openal-hang: %s called on the main thread\n", name);
    abort();
  }
  for (;;) pause();
}

#define STUCK(name) \
  void name(void); \
  void name(void) { Stuck(#name); }

STUCK(alcCaptureCloseDevice)
STUCK(alcCaptureOpenDevice)
STUCK(alcCaptureSamples)
STUCK(alcCaptureStart)
STUCK(alcCaptureStop)
STUCK(alcCloseDevice)
STUCK(alcCreateContext)
STUCK(alcDestroyContext)
STUCK(alcGetContextsDevice)
STUCK(alcGetCurrentContext)
STUCK(alcGetError)
STUCK(alcGetIntegerv)
STUCK(alcGetProcAddress)
STUCK(alcGetString)
STUCK(alcIsExtensionPresent)
STUCK(alcMakeContextCurrent)
STUCK(alcOpenDevice)
STUCK(alcProcessContext)
STUCK(alcSuspendContext)
STUCK(alBufferData)
STUCK(alDeleteBuffers)
STUCK(alDeleteSources)
STUCK(alGenBuffers)
STUCK(alGenSources)
STUCK(alGetEnumValue)
STUCK(alGetError)
STUCK(alGetProcAddress)
STUCK(alGetSourcef)
STUCK(alGetSourcei)
STUCK(alGetString)
STUCK(alIsExtensionPresent)
STUCK(alListenerf)
STUCK(alSource3f)
STUCK(alSourcef)
STUCK(alSourcei)
STUCK(alSourcePause)
STUCK(alSourcePlay)
STUCK(alSourceQueueBuffers)
STUCK(alSourceStop)
STUCK(alSourceUnqueueBuffers)
