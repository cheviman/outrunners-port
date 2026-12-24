/**
 *    Name:        kept_files.h
 *    Description: the files with what the game keeps (the settings, the EEPROM, the bookkeeping and the records),
 *                 written soon after it changes, without holding a frame
 *    Version:     0.1.0
 *    Created:     23-12-2026
 *    Modified:    23-12-2026
 *    Author:      Sebastian Toyos
 *
 *    license:BSD-3-Clause
 */
#ifndef ORUNNERS_KEPT_FILES_H
#define ORUNNERS_KEPT_FILES_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define KEPT_FILE_MOST 2048    /* the bytes of the longest of them */

/* The file's bytes as the game has them now, in 'bytes' (KEPT_FILE_MOST of them); 0 where there is nothing to write.
   'whole' false leaves out (zeroes) what is not worth a write by itself: a clock, which would have the file written
   each second for as long as the game runs */
typedef size_t (*kept_contents)(uint8_t *bytes, bool whole);

/* Before the file is read: 'path' kept from now on, what 'contents' gives. A write cut short the last time (the
   machine off, the game killed) is put right, the file as it was or as it was to be */
void kept_file_open(const char *path, kept_contents contents);

/* After the files were read: what the game has now is what they have */
void kept_files_read(void);

/* Each frame: a file whose contents changed, and have stayed as they are for half a second, is written by a thread */
void kept_files_frame(void);

/* The files not written yet, now, before it comes back: the game about to end, or the system about to stop it */
void kept_files_save(void);

#endif
