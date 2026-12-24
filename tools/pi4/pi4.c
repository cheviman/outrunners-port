/**
 *    Name:        pi4.c
 *    Description: a Raspberry Pi 4's GPU made up: the kernel's side of Mesa's v3d driver, with time in it
 *    Version:     0.1.0
 *    Created:     23-12-2026
 *    Modified:    23-12-2026
 *    Author:      Sebastian Toyos
 *
 *    license:BSD-3-Clause
 *    Not a file of the game's: patch_mesa.py puts it into Mesa's src/broadcom/drm-shim/v3d_noop.c, the device with no
 *    GPU behind it that Mesa's own tools compile shaders with. The driver above it is the Raspberry Pi 4's as it is:
 *    it cuts the frames into jobs, and it waits for the GPU where it waits on a real one. Here a job takes the time
 *    the GPU would (its pixels times their shader's instructions, its tiles read and written: patch_mesa.py has the
 *    driver say them, pi4_job_asks), after the jobs before it; a wait for a buffer sleeps until the last job with it is
 *    over; and pi4_present is the screen: a frame is shown at the first refresh after its last job, one a refresh, and
 *    the game goes on when a buffer is free. Nothing is drawn.
 *
 *    From the environment:
 *      PI4_SCALE      the GPU's time, times this (1): what the model leaves out; README.md has how it is set
 *      PI4_HZ         its clock (500e6); 8 QPUs of 4 pixels a clock
 *      PI4_BANDWIDTH  bytes a second for the tiles read and written (4e9)
 *      PI4_JOB        ms a job takes beside its pixels (0.05)
 *      PI4_CPU        ms the game's own work takes a frame, more than here (4)
 *      PI4_BUFFERS    the screen's buffers (3)
 *      PI4_REFRESH    its refreshes a second (60)
 *      PI4_RUNS       "SIZE=COUNT,...": the instructions a pixel runs of a shader with ways it does not take
 *      PI4_OUT        a line for every 60 frames of the game's ("pi4.out"): pi4_check.py reads them
 *      PI4_TRACE      each frame's jobs and waits, into this file
 */
#include <errno.h>
#include <string.h>
#include <time.h>

#define PI4_API __attribute__((visibility("default")))
#define PI4_MOST_BUFFERS 8

/* What a job asks of the GPU */
struct pi4_job
{
	double instructions;    /* its pixels, times what each runs */
	double bytes;           /* its tiles, read and written */
	int draws;
	char what[48];          /* (for the trace: thousands of pixels * their shader's size, each draw) */
};

PI4_API void pi4_job_asks(const struct pi4_job *job);
PI4_API void pi4_present(int paced, unsigned frame, unsigned left_out);

static struct
{
	struct pi4_job next;    /* the job the driver is about to hand over */
	double free;            /* when the GPU is through with what it has, ms */
	double *until;          /* and with each buffer, by its handle */
	uint32_t handles;
	double busy, blocked;   /* this frame's time of the GPU's, and what the game waited for it */
	int jobs, waits;
} pi4;

static double pi4_setting(const char *name, double otherwise)
{
	const char *const value = getenv(name);

	return value && *value ? atof(value) : otherwise;
}

static double pi4_now(void)
{
	struct timespec now;

	clock_gettime(CLOCK_MONOTONIC, &now);
	return (double)now.tv_sec * 1e3 + (double)now.tv_nsec / 1e6;
}

static void pi4_sleep_until(double when)
{
	for (double now = pi4_now(); now < when; now = pi4_now())
		if (when - now > 0.3)
		{
			const double left = when - now - 0.2 > 900.0 ? 900.0 : when - now - 0.2;
			const struct timespec time = { 0, (long)(left * 1e6) };

			nanosleep(&time, NULL);
		}
}

static FILE *pi4_trace(void)
{
	static FILE *file;
	static bool tried;

	if (!tried)
	{
		const char *const name = getenv("PI4_TRACE");

		tried = true;
		file = name ? fopen(name, "w") : NULL;
	}
	return file;
}

static double *pi4_until(uint32_t handle)
{
	if (handle >= pi4.handles)
	{
		const uint32_t handles = handle * 2 + 256;

		pi4.until = realloc(pi4.until, handles * sizeof(double));
		memset(&pi4.until[pi4.handles], 0, (handles - pi4.handles) * sizeof(double));
		pi4.handles = handles;
	}
	return &pi4.until[handle];
}

PI4_API void pi4_job_asks(const struct pi4_job *job)
{
	pi4.next = *job;
}

/* DRM_V3D_SUBMIT_CL */
static int pi4_submit(int fd, unsigned long request, void *arg)
{
	static double instruction, byte, job;
	const struct drm_v3d_submit_cl *const submit = arg;
	const uint32_t *const handles = (const uint32_t *)(uintptr_t)submit->bo_handles;
	const double now = pi4_now();
	double takes;

	if (instruction == 0.0)
	{
		instruction = 1e3 / (pi4_setting("PI4_HZ", 500e6) * 32) * pi4_setting("PI4_SCALE", 1);
		byte = 1e3 / pi4_setting("PI4_BANDWIDTH", 4e9);
		job = pi4_setting("PI4_JOB", 0.05);
	}
	takes = pi4.next.instructions * instruction + pi4.next.bytes * byte + job;
	pi4.free = (pi4.free > now ? pi4.free : now) + takes;
	pi4.busy += takes;
	pi4.jobs++;
	for (uint32_t index = 0; index < submit->bo_handle_count; index++)
		*pi4_until(handles[index]) = pi4.free;
	if (pi4_trace())
		fprintf(pi4_trace(), "  job %-48s %2d draws %5.0f KB %6.2f ms\n", pi4.next.what, pi4.next.draws,
			pi4.next.bytes / 1024, takes);
	memset(&pi4.next, 0, sizeof(pi4.next));
	return 0;
}

/* DRM_V3D_WAIT_BO */
static int pi4_wait(int fd, unsigned long request, void *arg)
{
	const struct drm_v3d_wait_bo *const wait = arg;
	const double until = *pi4_until(wait->handle), now = pi4_now();

	if (until <= now)
		return 0;
	if (wait->timeout_ns == 0)
	{
		errno = ETIME;
		return -1;
	}
	pi4_sleep_until(until);
	pi4.waits++;
	pi4.blocked += pi4_now() - now;
	if (pi4_trace())
		fprintf(pi4_trace(), "  WAIT %.2f ms\n", pi4_now() - now);
	return 0;
}

/* The frame handed to the screen: back when a buffer is free. 'paced', whether the screen's refresh has the game's
   pace; 'frame', the game's; 'left_out', its frames not shown so far */
PI4_API void pi4_present(int paced, unsigned frame, unsigned left_out)
{
	static double period, cpu, flips[PI4_MOST_BUFFERS], start, busy, blocked;
	static int buffers, count, held, frames, jobs, waits;
	static unsigned start_frame, start_out;
	static FILE *out;
	double now = pi4_now(), flip, before;

	if (!buffers)
	{
		const char *const name = getenv("PI4_OUT");

		buffers = (int)pi4_setting("PI4_BUFFERS", 3);
		if (buffers < 2 || buffers > PI4_MOST_BUFFERS)
			buffers = 3;
		period = 1e3 / pi4_setting("PI4_REFRESH", 60);
		cpu = pi4_setting("PI4_CPU", 4);
		out = fopen(name ? name : "pi4.out", "w");
		start = now;
		start_frame = frame;
	}
	/* the refresh this frame is shown at: the first after the GPU is through, and after the last one's */
	before = flips[(count + PI4_MOST_BUFFERS - 1) % PI4_MOST_BUFFERS];
	flip = pi4.free > now ? pi4.free : now;
	flip = ((double)(long long)(flip / period) + 1) * period;
	if (count && flip < before + period * 0.99)
		flip = before + period;
	held += count && flip > before + period * 1.5;    /* (a refresh with the last frame still there) */
	flips[count++ % PI4_MOST_BUFFERS] = flip;
	if (count >= buffers)
		pi4_sleep_until(flips[(count - (buffers - 1)) % PI4_MOST_BUFFERS]);
	busy += pi4.busy;
	blocked += pi4.blocked;
	jobs += pi4.jobs;
	waits += pi4.waits;
	frames++;
	if (pi4_trace())
		fprintf(pi4_trace(), "frame %u: gpu %.2f ms, %d jobs, %d waits, %.2f ms\n", frame, pi4.busy, pi4.jobs, pi4.waits,
			pi4.blocked);
	pi4.busy = pi4.blocked = 0;
	pi4.jobs = pi4.waits = 0;
	if (frame - start_frame >= 60)
	{
		now = pi4_now();
		if (out)
		{
			fprintf(out, "%u game %.1f shown %.1f held %d left_out %u gpu %.2f jobs %.1f waits %.1f blocked %.2f pace %s\n",
				frame, (frame - start_frame) * 1e3 / (now - start), frames * 1e3 / (now - start), held, left_out - start_out,
				busy / frames, (double)jobs / frames, (double)waits / frames, blocked / frames, paced ? "screen" : "clock");
			fflush(out);
		}
		start = now;
		start_frame = frame;
		start_out = left_out;
		frames = held = jobs = waits = 0;
		busy = blocked = 0;
	}
	if (cpu > 0)
		pi4_sleep_until(pi4_now() + cpu);
}
