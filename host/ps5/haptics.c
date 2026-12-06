/* (Longshot Oberon) The game's HD rumble on the DualSense's actuators (host/ps5/haptics.h).

   A PS5 title drives the DualSense's two voice-coil actuators as sound: an audio output port of type 10 (the pad's
   vibration) opened for the pad's user, 16-bit stereo at 48 kHz, one channel per actuator (left, right), with the pad in
   vibration mode 1 (advanced). Mode 2 (compatible, the DualShock 4's two-motor rumble) is what host/ps5/platform.c sets
   when it opens a pad.

   The game's vibration value is two (amplitude, frequency) bands per side, which maps onto an actuator directly: a side's
   samples are the sum of the two sines, their phases kept across grains, the amplitudes ramped over each 256-frame grain
   (5.3 ms) so a change does not click, scaled by HAPTICS_GAIN and soft-clipped (tanh), so one band reaches near full drive
   and two loud ones round off instead of clipping. The amplitudes arrive through OoT's curve for its small values and the
   menu's Rumble strength (host/pad_sdl.c), as a Switch controller's HD rumble gets them. A side not set for 250 ms fades out
   (the pad poll stopped). sceAudioOutOutput blocks until the port takes the next grain, so it paces the feeder thread.

   Any failure puts the pad back in mode 2 and haptics_active answers false: the two-motor rumble takes over. A path that
   failed while playing (the output kept failing: the pad dropped off, say) is started again every HAPTICS_RETRY_NS until it
   plays again, so a pad that comes back gets its HD rumble back (a start refused while it is away is retried too, and
   said once); a path the console refused at its very first start is not asked again.
   HOS_PS5_HAPTICS=0 (or HOS_HD_RUMBLE=0) in longshot_env.txt: never started, the two-motor rumble as before.
   HOS_PS5_HAPTICS_GAIN=0.5 to 4 (default 2): how hard the actuators are driven. The values
   arrive after OoT's curve for its small amplitudes, so small rumbles are already stronger than the game's raw values. */
#include "haptics.h"

#include <math.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "platform.h"

int sceAudioOutInit(void);
int sceAudioOutOpen(int32_t user, int32_t type, int32_t index, uint32_t grain, uint32_t rate, uint32_t param);
int sceAudioOutOutput(int32_t port, const void *samples);
int sceAudioOutClose(int32_t port);
int scePadSetVibrationMode(int32_t handle, int32_t mode);
int sceKernelUsleep(uint32_t microseconds);

#define HAPTICS_PORT_VIBRATION 10
#define HAPTICS_S16_STEREO 1
#define HAPTICS_RATE 48000
#define HAPTICS_GRAIN 256
#define HAPTICS_MODE_ADVANCED 1
#define HAPTICS_MODE_COMPATIBLE 2
#define HAPTICS_GAIN 2.0f   /* (the default: HOS_PS5_HAPTICS_GAIN) */
#define HAPTICS_STALE_NS 250000000LL
#define HAPTICS_MODE_AGAIN_NS 2000000000LL   /* (a pad opened again is in mode 2: the mode is set again now and then) */
#define HAPTICS_MAX_ERRORS 50                /* failed outputs in a row before the path gives up */
#define HAPTICS_RETRY_NS 5000000000LL        /* after a failure while playing, the path is started again this much later */
#define HAPTICS_ALREADY_INITIALISED ((int)0x8026000e)
#define HAPTICS_TWO_PI 6.28318530718f

struct side {
   float amp_low, freq_low, amp_high, freq_high;
   long long at; /* when it was set (ns), 0 never */
};

static pthread_mutex_t want_lock = PTHREAD_MUTEX_INITIALIZER;
static struct side want[2];
static atomic_int state;   /* 0 not started, 1 playing, -1 off */
static atomic_bool stopping;
static pthread_t feeder_thread;
static bool feeder_started;   /* (joined by haptics_stop, also after the feeder gave up) */
static float gain = HAPTICS_GAIN;
static atomic_llong retry_at;   /* when a path that failed while playing is started again, 0 never */
static atomic_bool played;      /* (a grain has gone out once: a later failure is retried) */
static atomic_int retries_failed;   /* retries that failed in a row since it last played (said once) */
static int32_t port = -1;

static long long
now_ns(void)
{
   struct timespec t;
   clock_gettime(CLOCK_MONOTONIC, &t);
   return (long long)t.tv_sec * 1000000000LL + t.tv_nsec;
}

static float
band_freq(float hz)
{
   return !(hz >= 20.0f) ? 20.0f : hz > 1300.0f ? 1300.0f : hz;   /* (also NaN) */
}

static float
clamp01(float v)
{
   return !(v > 0.0f) ? 0.0f : v > 1.0f ? 1.0f : v;   /* (also NaN) */
}

/* The pad's handle now (it changes when the pad is opened again), -1 when player 0 has none. */
static int32_t
pad_handle(void)
{
   int32_t user, handle;
   return pad_player_ids(0, &user, &handle) ? handle : -1;
}

/* Back to the two-motor rumble; again_ns > 0: started again that much later (haptics_active). */
static void
give_back(const char *why, int rc, long long again_ns)
{
   if (atomic_load(&retries_failed))
      ;   /* (a retry refused again: said the first time) */
   else if (again_ns > 0)
      say("haptics: off (%s, 0x%08x): the two-motor rumble plays the game's rumble, tried again every %.0f s", why,
          (unsigned)rc, (double)again_ns / 1e9);
   else
      say("haptics: off (%s, 0x%08x): the two-motor rumble plays the game's rumble", why, (unsigned)rc);
   atomic_store(&retry_at, again_ns > 0 ? now_ns() + again_ns : 0);
   const int32_t handle = pad_handle();
   if (handle >= 0)
      (void)scePadSetVibrationMode(handle, HAPTICS_MODE_COMPATIBLE);
   if (port >= 0)
      (void)sceAudioOutClose(port);
   port = -1;
   atomic_store(&state, -1);
}

static void *
feeder(void *unused)
{
   (void)unused;
   static int16_t grain[HAPTICS_GRAIN * 2] __attribute__((aligned(64)));
   float amp_low[2] = {0}, amp_high[2] = {0}, phase_low[2] = {0}, phase_high[2] = {0};
   long long moded = now_ns();
   int errors = 0;
   bool out_once = false;   /* (a grain went out in this run of the feeder) */
   while (!atomic_load(&stopping)) {
      struct side w[2];
      pthread_mutex_lock(&want_lock);
      memcpy(w, want, sizeof w);
      pthread_mutex_unlock(&want_lock);
      const long long now = now_ns();
      if (now - moded > HAPTICS_MODE_AGAIN_NS) {
         const int32_t handle = pad_handle();
         if (handle >= 0)
            (void)scePadSetVibrationMode(handle, HAPTICS_MODE_ADVANCED);
         moded = now;
      }
      for (int s = 0; s < 2; s++) {
         const int live = w[s].at != 0 && now - w[s].at <= HAPTICS_STALE_NS;
         const float to_low = live ? clamp01(w[s].amp_low) : 0.0f, to_high = live ? clamp01(w[s].amp_high) : 0.0f;
         const float step_low = HAPTICS_TWO_PI * band_freq(w[s].freq_low) / HAPTICS_RATE;
         const float step_high = HAPTICS_TWO_PI * band_freq(w[s].freq_high) / HAPTICS_RATE;
         for (int i = 0; i < HAPTICS_GRAIN; i++) {
            const float t = (float)(i + 1) / HAPTICS_GRAIN;
            const float a = amp_low[s] + (to_low - amp_low[s]) * t, b = amp_high[s] + (to_high - amp_high[s]) * t;
            const float v = tanhf(gain * (a * sinf(phase_low[s]) + b * sinf(phase_high[s])));
            phase_low[s] += step_low;
            phase_high[s] += step_high;
            if (phase_low[s] >= HAPTICS_TWO_PI)
               phase_low[s] -= HAPTICS_TWO_PI;
            if (phase_high[s] >= HAPTICS_TWO_PI)
               phase_high[s] -= HAPTICS_TWO_PI;
            grain[2 * i + s] = (int16_t)(v * 32767.0f);
         }
         amp_low[s] = to_low;
         amp_high[s] = to_high;
      }
      const int rc = sceAudioOutOutput(port, grain);   /* (blocks for the grain) */
      if (rc >= 0) {
         errors = 0;
         if (!out_once) {   /* (it plays: a later failure is retried, and said again) */
            out_once = true;
            atomic_store(&played, true);
            atomic_store(&retries_failed, 0);
         }
         continue;
      }
      if (++errors == 1 && !atomic_load(&retries_failed))
         say("haptics: output failed (0x%08x)", (unsigned)rc);
      if (errors >= HAPTICS_MAX_ERRORS) {
         /* (a path that never played is not retried; one that did is, every HAPTICS_RETRY_NS, quietly until it plays) */
         const bool retry = atomic_load(&played);
         give_back("the output keeps failing", rc, retry ? HAPTICS_RETRY_NS : 0);
         if (retry && !out_once)
            atomic_fetch_add(&retries_failed, 1);
         return NULL;
      }
      sceKernelUsleep(5000);
   }
   (void)sceAudioOutOutput(port, NULL);
   return NULL;
}

static int
switched_off(void)
{
   const char *a = getenv("HOS_PS5_HAPTICS"), *b = getenv("HOS_HD_RUMBLE");
   return (a && !strcmp(a, "0")) || (b && !strcmp(b, "0"));
}

/* Starts the path: player 0's vibration port and the pad's advanced mode. */
static int
start(void)
{
   if (switched_off()) {
      say("haptics: off (HOS_PS5_HAPTICS=0 or HOS_HD_RUMBLE=0): the two-motor rumble plays the game's rumble");
      atomic_store(&state, -1);
      return 0;
   }
   int32_t user, handle;
   if (!pad_player_ids(0, &user, &handle))
      return -2;   /* (no pad yet: asked again at the next poll) */
   static bool gain_read;   /* (read once: a retry does not say it again) */
   const char *g = gain_read ? NULL : getenv("HOS_PS5_HAPTICS_GAIN");
   gain_read = true;
   if (g && *g) {
      const float v = strtof(g, NULL);
      if (v >= 0.5f && v <= 4.0f)
         gain = v;
      else
         say("haptics: HOS_PS5_HAPTICS_GAIN=%s is not 0.5 to 4: %.1f", g, (double)gain);
   }
   const long long again = atomic_load(&played) ? HAPTICS_RETRY_NS : 0;   /* (a refusal once it has played: tried again) */
   const int init = sceAudioOutInit();
   if (init < 0 && init != HAPTICS_ALREADY_INITIALISED)
      say("haptics: sceAudioOutInit 0x%08x", (unsigned)init);
   port = sceAudioOutOpen(user, HAPTICS_PORT_VIBRATION, 0, HAPTICS_GRAIN, HAPTICS_RATE, HAPTICS_S16_STEREO);
   if (port < 0) {
      const int refused = port;
      port = -1;
      give_back("the vibration port was refused", refused, again);
      if (again > 0)
         atomic_fetch_add(&retries_failed, 1);
      return 0;
   }
   const int rc = scePadSetVibrationMode(handle, HAPTICS_MODE_ADVANCED);
   if (rc != 0) {
      give_back("advanced vibration mode refused", rc, again);
      if (again > 0)
         atomic_fetch_add(&retries_failed, 1);
      return 0;
   }
   atomic_store(&stopping, false);
   atomic_store(&state, 1);   /* (before the feeder runs: a give_back of its own then wins) */
   if (pthread_create(&feeder_thread, NULL, feeder, NULL) != 0) {
      give_back("no thread", 0, again);
      if (again > 0)
         atomic_fetch_add(&retries_failed, 1);
      return 0;
   }
   feeder_started = true;
   if (!atomic_load(&retries_failed))
      say("haptics: on: the game's HD rumble plays on the DualSense's actuators (port %d, user %d, gain %.1f)", (int)port,
       (int)user, (double)gain);
   return 1;
}

bool
haptics_active(void)
{
   static pthread_mutex_t start_lock = PTHREAD_MUTEX_INITIALIZER;
   const int s = atomic_load(&state);
   if (s > 0)
      return true;
   if (s < 0) {
      const long long at = atomic_load(&retry_at);
      if (!at || now_ns() < at)
         return false;
   }
   pthread_mutex_lock(&start_lock);
   if (atomic_load(&state) < 0) {   /* (the retry: the feeder that gave up has returned) */
      const long long at = atomic_load(&retry_at);
      if (at && now_ns() >= at) {
         if (feeder_started) {
            pthread_join(feeder_thread, NULL);
            feeder_started = false;
         }
         atomic_store(&retry_at, 0);
         atomic_store(&state, 0);
         if (!atomic_load(&retries_failed))
            say("haptics: starting again");
      }
   }
   if (atomic_load(&state) == 0)
      (void)start();   /* (start sets the state itself: 1 before its feeder runs, -1 through give_back; no pad yet: stays 0) */
   pthread_mutex_unlock(&start_lock);
   return atomic_load(&state) > 0;
}

void
haptics_set(int side, float amp_low, float freq_low, float amp_high, float freq_high)
{
   if (side < 0 || side > 1)
      return;
   pthread_mutex_lock(&want_lock);
   want[side] = (struct side){amp_low, freq_low, amp_high, freq_high, now_ns()};
   pthread_mutex_unlock(&want_lock);
}

void
haptics_stop(void)
{
   if (!feeder_started)
      return;
   atomic_store(&stopping, true);
   pthread_join(feeder_thread, NULL);   /* (also a feeder that gave up: it has returned, and is joined here) */
   feeder_started = false;
   if (atomic_load(&state) <= 0)
      return;   /* (give_back already put the pad in mode 2 and closed the port) */
   const int32_t handle = pad_handle();
   if (handle >= 0)
      (void)scePadSetVibrationMode(handle, HAPTICS_MODE_COMPATIBLE);
   if (port >= 0)
      (void)sceAudioOutClose(port);
   port = -1;
   atomic_store(&state, -1);
}
