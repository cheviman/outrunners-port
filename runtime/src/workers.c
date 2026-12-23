/**
 *    Name:        workers.c
 *    Description: threads that take bands of a frame's rows (workers.h): Windows' threads, POSIX threads, or
 *                 on the Switch libnx's, each on a core of its own
 *    Version:     0.1.1
 *    Created:     23-10-2026
 *    Modified:    23-12-2026
 *    Author:      Sebastian Toyos
 *
 *    license:BSD-3-Clause
 *    Each call is a new job of some bands more than threads: the threads wake and, as the caller does, take one
 *    after another till there are none left; the caller waits for those begun. Rows are split evenly, so the bands
 *    differ by one row at most.
 */
#include "s32/workers.h"

#include <stddef.h>
#include <stdint.h>

#if defined(_WIN32)
#include <windows.h>
typedef SRWLOCK pool_lock;
typedef CONDITION_VARIABLE pool_signal;
#define LOCK(lock) AcquireSRWLockExclusive(lock)
#define UNLOCK(lock) ReleaseSRWLockExclusive(lock)
#define WAIT(signal, lock) SleepConditionVariableSRW(signal, lock, INFINITE, 0)
#define WAKE_ALL(signal) WakeAllConditionVariable(signal)
#define WAKE(signal) WakeConditionVariable(signal)
#elif defined(__SWITCH__)
#include <switch.h>
typedef Mutex pool_lock;
typedef CondVar pool_signal;
#define LOCK(lock) mutexLock(lock)
#define UNLOCK(lock) mutexUnlock(lock)
#define WAIT(signal, lock) condvarWait(signal, lock)
#define WAKE_ALL(signal) condvarWakeAll(signal)
#define WAKE(signal) condvarWakeOne(signal)
#else
#include <pthread.h>
typedef pthread_mutex_t pool_lock;
typedef pthread_cond_t pool_signal;
#define LOCK(lock) pthread_mutex_lock(lock)
#define UNLOCK(lock) pthread_mutex_unlock(lock)
#define WAIT(signal, lock) pthread_cond_wait(signal, lock)
#define WAKE_ALL(signal) pthread_cond_broadcast(signal)
#define WAKE(signal) pthread_cond_signal(signal)
#endif

#define WORKERS_MOST 7
#define BANDS_EACH   3    /* the bands of a job for each thread */

static struct
{
	int count;
	pool_lock lock;
	pool_signal job_ready;
	pool_signal job_done;
	unsigned job;            /* the job's number: a worker looks at each once */
	int bands;               /* its bands, those taken and those done */
	int taken;
	int done;
	s32_rows_work work;
	void *context;
	int first;
	int last;
#ifdef __SWITCH__
	Thread threads[WORKERS_MOST];
#endif
} pool;

/* The job's bands, one after another while there are any left to take, with the pool locked. A thread takes the next
   when it is free, and a band is waited for only once it is begun: a worker whose core has something else to do (on the
   Switch a second machine's thread, which it does not interrupt) takes none, and holds nobody */
static void take_bands(void)
{
	while (pool.taken < pool.bands)
	{
		const s32_rows_work work = pool.work;
		void *const context = pool.context;
		const int rows = pool.last - pool.first + 1;
		const int band = pool.taken++;
		const int from = pool.first + rows * band / pool.bands;
		const int to = pool.first + rows * (band + 1) / pool.bands - 1;

		UNLOCK(&pool.lock);
		if (from <= to)
			work(context, from, to);
		LOCK(&pool.lock);
		if (++pool.done == pool.bands)
			WAKE(&pool.job_done);
	}
}

static void worker_loop(void)
{
	unsigned seen = 0;

	LOCK(&pool.lock);
	for (;;)
	{
		while (pool.job == seen)
			WAIT(&pool.job_ready, &pool.lock);
		seen = pool.job;
		take_bands();
	}
}

#if defined(_WIN32)
static DWORD WINAPI worker_entry(LPVOID unused)
{
	(void)unused;
	worker_loop();
	return 0;
}
#elif defined(__SWITCH__)
static void worker_entry(void *unused)
{
	(void)unused;
	worker_loop();
}
#else
static void *worker_entry(void *unused)
{
	(void)unused;
	worker_loop();
	return NULL;
}
#endif

void s32_workers_start(int count)
{
	if (pool.count > 0 || count <= 0)
		return;
	if (count > WORKERS_MOST)
		count = WORKERS_MOST;
#if defined(_WIN32)
	InitializeSRWLock(&pool.lock);
	InitializeConditionVariable(&pool.job_ready);
	InitializeConditionVariable(&pool.job_done);
#elif defined(__SWITCH__)
	mutexInit(&pool.lock);
	condvarInit(&pool.job_ready);
	condvarInit(&pool.job_done);
#else
	pthread_mutex_init(&pool.lock, NULL);
	pthread_cond_init(&pool.job_ready, NULL);
	pthread_cond_init(&pool.job_done, NULL);
#endif
	for (int number = 0; number < count; number++)
	{
#if defined(_WIN32)
		HANDLE thread = CreateThread(NULL, 0, worker_entry, NULL, 0, NULL);

		if (!thread)
			break;
		CloseHandle(thread);
#elif defined(__SWITCH__)
		/* (an application has cores 0 to 2: the workers on the two after the caller's, which is 0 but for a second
		   machine's thread) */
		if (R_FAILED(threadCreate(&pool.threads[number], worker_entry, NULL, NULL, 0x10000, 0x2C,
			(int)(svcGetCurrentProcessorNumber() + 1 + (u32)number) % 3)) || R_FAILED(threadStart(&pool.threads[number])))
			break;
#else
		pthread_t thread;

		if (pthread_create(&thread, NULL, worker_entry, NULL) != 0)
			break;
		pthread_detach(thread);
#endif
		pool.count++;
	}
}

int s32_workers_count(void)
{
	return pool.count;
}

void s32_workers_rows(s32_rows_work work, void *context, int first, int last)
{
	if (pool.count == 0)
	{
		work(context, first, last);
		return;
	}
	LOCK(&pool.lock);
	pool.work = work;
	pool.context = context;
	pool.first = first;
	pool.last = last;
	pool.bands = BANDS_EACH * (pool.count + 1);
	pool.taken = 0;
	pool.done = 0;
	pool.job++;
	WAKE_ALL(&pool.job_ready);
	take_bands();
	while (pool.done < pool.bands)
		WAIT(&pool.job_done, &pool.lock);
	UNLOCK(&pool.lock);
}
