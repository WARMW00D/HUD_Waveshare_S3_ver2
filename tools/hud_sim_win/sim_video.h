#ifndef SIM_VIDEO_H
#define SIM_VIDEO_H

#include <windows.h>
#include <stdint.h>

enum { SIM_VIDEO_FPS = 25 };

BOOL sim_video_active(void);
HRESULT sim_video_start(const wchar_t *path);
HRESULT sim_video_write(const uint32_t *pixels, unsigned frames);
void sim_video_stop(void);

#endif
