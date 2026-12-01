#define COBJMACROS
#include "sim_video.h"
#include <objidl.h>
#include <vfw.h>
#include "sim_core.h"

int WINAPI GdipCreateBitmapFromScan0(INT w, INT h, INT stride, INT format, BYTE *scan0, void **bitmap);
int WINAPI GdipSaveImageToStream(void *image, IStream *stream, const CLSID *encoder, const void *params);
int WINAPI GdipDisposeImage(void *image);

#define VIDEO_MJPG mmioFOURCC('M', 'J', 'P', 'G')
#define GP_PIXFMT_32RGB 0x00022009

static const CLSID jpeg_encoder = {0x557cf401, 0x1a04, 0x11d3, {0x9a, 0x73, 0, 0, 0xf8, 0x1e, 0xf3, 0x2e}};
static BOOL initialized;
static PAVIFILE file;
static PAVISTREAM video;
static LONG frame_count;
static uint64_t payload_size;

BOOL sim_video_active(void)
{
    return video != NULL;
}

HRESULT sim_video_start(const wchar_t *path)
{
    if (sim_video_active()) return E_UNEXPECTED;
    HANDLE reserved = CreateFileW(path, GENERIC_WRITE, 0, NULL, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, NULL);
    if (reserved == INVALID_HANDLE_VALUE) return HRESULT_FROM_WIN32(GetLastError());
    CloseHandle(reserved);
    AVIFileInit();
    initialized = TRUE;

    HRESULT hr = AVIFileOpenW(&file, path, OF_CREATE | OF_WRITE | OF_SHARE_DENY_WRITE, NULL);
    if (SUCCEEDED(hr)) {
        AVISTREAMINFOW info = {0};
        info.fccType = streamtypeVIDEO;
        info.fccHandler = VIDEO_MJPG;
        info.dwScale = 1;
        info.dwRate = SIM_VIDEO_FPS;
        info.dwSuggestedBufferSize = SIM_W * SIM_H * 3;
        info.dwQuality = (DWORD)-1;
        SetRect(&info.rcFrame, 0, 0, SIM_W, SIM_H);
        hr = AVIFileCreateStreamW(file, &video, &info);
    }
    if (SUCCEEDED(hr)) {
        BITMAPINFOHEADER format = {0};
        format.biSize = sizeof(format);
        format.biWidth = SIM_W;
        format.biHeight = SIM_H;
        format.biPlanes = 1;
        format.biBitCount = 24;
        format.biCompression = VIDEO_MJPG;
        format.biSizeImage = SIM_W * SIM_H * 3;
        hr = AVIStreamSetFormat(video, 0, &format, sizeof(format));
    }
    if (FAILED(hr)) {
        sim_video_stop();
        DeleteFileW(path);
    }
    frame_count = 0;
    payload_size = 0;
    return hr;
}

HRESULT sim_video_write(const uint32_t *pixels, unsigned frames)
{
    if (!video || !frames) return E_INVALIDARG;
    IStream *jpeg = NULL;
    HRESULT hr = CreateStreamOnHGlobal(NULL, TRUE, &jpeg);
    if (FAILED(hr)) return hr;

    void *bitmap = NULL;
    if (GdipCreateBitmapFromScan0(SIM_W, SIM_H, SIM_W * 4, GP_PIXFMT_32RGB, (BYTE *)pixels, &bitmap) != 0)
        hr = E_FAIL;
    if (SUCCEEDED(hr) && GdipSaveImageToStream(bitmap, jpeg, &jpeg_encoder, NULL) != 0)
        hr = E_FAIL;
    if (bitmap) GdipDisposeImage(bitmap);

    STATSTG stat;
    if (SUCCEEDED(hr)) hr = IStream_Stat(jpeg, &stat, STATFLAG_NONAME);
    HGLOBAL memory = NULL;
    if (SUCCEEDED(hr)) hr = GetHGlobalFromStream(jpeg, &memory);
    if (SUCCEEDED(hr)) {
        /* Размер классического AVI вместе с индексом должен остаться ниже 2 ГиБ. */
        const uint64_t cap = UINT64_C(1800) * 1024 * 1024;
        const uint64_t size = stat.cbSize.QuadPart;
        if (!size || payload_size + (size + 32) * frames > cap) {
            hr = HRESULT_FROM_WIN32(ERROR_FILE_TOO_LARGE);
        } else {
            void *data = GlobalLock(memory);
            if (!data) {
                hr = E_FAIL;
            } else {
                for (unsigned i = 0; i < frames && SUCCEEDED(hr); ++i) {
                    hr = AVIStreamWrite(video, frame_count, 1, data, (LONG)size, AVIIF_KEYFRAME, NULL, NULL);
                    if (SUCCEEDED(hr)) {
                        ++frame_count;
                        payload_size += size + 32;
                    }
                }
                GlobalUnlock(memory);
            }
        }
    }
    IStream_Release(jpeg);
    return hr;
}

void sim_video_stop(void)
{
    if (video) AVIStreamRelease(video);
    if (file) AVIFileRelease(file);
    video = NULL;
    file = NULL;
    if (initialized) AVIFileExit();
    initialized = FALSE;
}
