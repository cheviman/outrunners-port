/**
 *    Name:        kept_files.c
 *    Description: the files with what the game keeps (kept_files.h)
 *    Version:     0.1.0
 *    Created:     23-12-2026
 *    Modified:    23-12-2026
 *    Author:      Sebastian Toyos
 *
 *    license:BSD-3-Clause
 *    A game is often left with no warning: the Switch's HOME, a handheld's power switch, a launcher that kills it.
 *    From 1.3.0 to 2.0.6 the files were written as the game was left alone, since a write to the disk can hold a frame,
 *    and on the Switch, whose menu has no EXIT, nothing was ever kept (issue 90). They are written as they change now,
 *    by a thread, one at a time, from a copy of their own.
 *
 *    Each is written beside the old one ("outrunners.ini.new") and takes its place once it is whole, so that a write
 *    cut short loses neither.
 */
#include "kept_files.h"
#include "port_sdl.h"

#include <stdio.h>
#include <string.h>

#define FILES_MOST    4
#define FRAMES_A_LOOK 30    /* half a second: OPTIONS' VOLUME held, or a race's end, is one write */

typedef struct
{
	size_t size;
	uint8_t bytes[KEPT_FILE_MOST];
} kept_bytes;

typedef struct
{
	char path[1024];
	kept_contents contents;
	kept_bytes written;          /* what the file has, whole */
	kept_bytes kept, seen;       /* what of it is worth a write, and what the game had of that at the last look */
	bool failed;                 /* the last write did not come out: again as the game ends */
} kept_file;

static kept_file files[FILES_MOST];
static int file_count;

/* the thread's write: the file, and its copy of the bytes */
static struct
{
	SDL_Thread *thread;
	SDL_AtomicInt over;
	kept_file *file;
	kept_bytes bytes;
	bool written;
} writing;

static bool there(const char *path)
{
	FILE *const probe = fopen(path, "rb");

	if (probe)
		fclose(probe);
	return probe != NULL;
}

static void new_path(const kept_file *file, char *path, size_t size)
{
	snprintf(path, size, "%s.new", file->path);
}

/* The new file in the old one's place. Where a file cannot take another's (Windows, the Switch's card) the old one goes
   first: with neither there, kept_file_open takes the new one */
static bool put_in_place(const char *from, const char *to)
{
	if (rename(from, to) == 0)
		return true;
	remove(to);
	return rename(from, to) == 0;
}

static bool write_file(const kept_file *file, const kept_bytes *bytes)
{
	char path[1040];
	FILE *output;
	bool whole;

	new_path(file, path, sizeof(path));
	output = fopen(path, "wb");
	if (!output)
	{
		/* (a folder that takes no new file, the old one its player's: over it, then) */
		output = fopen(file->path, "wb");
		return output && (fwrite(bytes->bytes, 1, bytes->size, output) == bytes->size) & (fclose(output) == 0);
	}
	whole = fwrite(bytes->bytes, 1, bytes->size, output) == bytes->size;
	whole = fclose(output) == 0 && whole;    /* (a full card may say so only here) */
	if (whole)
		return put_in_place(path, file->path);
	remove(path);
	return false;
}

static int SDLCALL write_thread(void *data)
{
	(void)data;
	writing.written = write_file(writing.file, &writing.bytes);
	SDL_SetAtomicInt(&writing.over, 1);
	return 0;
}

/* The thread's write over, waited for; what it says in its file */
static void end_writing(void)
{
	if (!writing.thread)
		return;
	SDL_WaitThread(writing.thread, NULL);
	writing.thread = NULL;
	writing.file->failed = !writing.written;
	if (!writing.written)
		fprintf(stderr, "%s cannot be written\n", writing.file->path);
}

static bool same(const kept_bytes *one, const kept_bytes *other)
{
	return one->size == other->size && memcmp(one->bytes, other->bytes, one->size) == 0;
}

void kept_file_open(const char *path, kept_contents contents)
{
	kept_file *const file = &files[file_count];
	char left[1040];

	if (file_count == FILES_MOST)
		return;
	file_count++;
	snprintf(file->path, sizeof(file->path), "%s", path);
	file->contents = contents;
	new_path(file, left, sizeof(left));
	if (!there(left))
		return;
	if (there(file->path))
		remove(left);    /* (cut short before it was whole: the old one stays) */
	else
		rename(left, file->path);
}

void kept_files_read(void)
{
	for (int index = 0; index < file_count; index++)
	{
		files[index].written.size = files[index].contents(files[index].written.bytes, true);
		files[index].kept.size = files[index].contents(files[index].kept.bytes, false);
		files[index].seen = files[index].kept;
	}
}

void kept_files_frame(void)
{
	static int frame;
	static kept_bytes now;    /* (the game's stack may be a small one) */

	if (writing.thread && SDL_GetAtomicInt(&writing.over))
		end_writing();
	if (++frame < FRAMES_A_LOOK)
		return;
	frame = 0;
	for (int index = 0; index < file_count; index++)
	{
		kept_file *const file = &files[index];

		now.size = file->contents(now.bytes, false);
		if (now.size && !writing.thread && !same(&now, &file->kept) && same(&now, &file->seen))
		{
			writing.file = file;
			writing.bytes.size = file->contents(writing.bytes.bytes, true);
			SDL_SetAtomicInt(&writing.over, 0);
			writing.thread = SDL_CreateThread(write_thread, "kept files", NULL);
			if (writing.thread)    /* (none: as the game ends) */
			{
				file->written = writing.bytes;
				file->kept = now;
			}
		}
		file->seen = now;
	}
}

void kept_files_save(void)
{
	static kept_bytes now;

	end_writing();
	for (int index = 0; index < file_count; index++)
	{
		kept_file *const file = &files[index];

		now.size = file->contents(now.bytes, true);
		if (!now.size || (same(&now, &file->written) && !file->failed))
			continue;
		file->failed = !write_file(file, &now);
		file->written = now;
		file->kept.size = file->contents(file->kept.bytes, false);
		if (file->failed)
			fprintf(stderr, "%s cannot be written\n", file->path);
	}
}
