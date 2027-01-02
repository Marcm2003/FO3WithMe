#include "capture.h"

#include <windows.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <codecapi.h>
#include <wincodec.h>
#include <wrl/client.h>

#include <cstdio>
#include <mutex>
#include <sstream>
#include <vector>

#include "fo3coop/devkit_frames.h"

using Microsoft::WRL::ComPtr;
using namespace fo3coop::devkit;

namespace dk {
namespace {

int64_t qpc() {
  LARGE_INTEGER t;
  QueryPerformanceCounter(&t);
  return t.QuadPart;
}

std::string hex(HRESULT hr) {
  char text[16];
  snprintf(text, sizeof text, "%08lX", static_cast<unsigned long>(hr));
  return text;
}

// The game's side of the shared memory.
struct Frames {
  HANDLE mapping = nullptr, event = nullptr;
  const uint8_t* view = nullptr;
  uint32_t width = 0, height = 0, stride = 0, slots = 0;

  ~Frames() {
    if (view) UnmapViewOfFile(view);
    if (mapping) CloseHandle(mapping);
    if (event) CloseHandle(event);
  }
  const FrameHeader* header() const { return reinterpret_cast<const FrameHeader*>(view); }
  const uint8_t* pixels(int64_t seq) const { return view + kFramesOffset + static_cast<size_t>(seq % slots) * stride * height; }

  bool open(const std::string& reply, std::string& why) {
    std::istringstream s(reply);
    std::string w, h, name;
    s >> w >> h >> name;
    mapping = OpenFileMappingA(FILE_MAP_READ, FALSE, name.c_str());
    event = OpenEventA(SYNCHRONIZE, FALSE, (name + "-ev").c_str());
    view = mapping ? static_cast<const uint8_t*>(MapViewOfFile(mapping, FILE_MAP_READ, 0, 0, 0)) : nullptr;
    if (!view || !event || header()->magic != kFramesMagic) return why = "cannot open the game's frames (error " + std::to_string(GetLastError()) + ")", false;
    width = header()->width, height = header()->height, stride = header()->stride, slots = header()->slots;
    MEMORY_BASIC_INFORMATION info{};
    VirtualQuery(view, &info, sizeof info);
    if (!slots || slots > kMaxFrameSlots || stride < width * 4 || info.RegionSize < kFramesOffset + static_cast<uint64_t>(stride) * height * slots)
      return why = "the game's frames make no sense", false;
    return true;
  }
};

// Packed BGRX to NV12, BT.709 limited range; rows [from, to), both even.
void toNv12(const uint8_t* src, uint32_t stride, uint32_t width, uint32_t height, uint8_t* dst, uint32_t from, uint32_t to) {
  uint8_t* uvPlane = dst + static_cast<size_t>(width) * height;
  for (uint32_t y = from; y < to; y += 2) {
    const uint8_t* a = src + static_cast<size_t>(y) * stride;
    const uint8_t* b = a + stride;
    uint8_t* ya = dst + static_cast<size_t>(y) * width;
    uint8_t* yb = ya + width;
    uint8_t* uv = uvPlane + static_cast<size_t>(y / 2) * width;
    for (uint32_t x = 0; x < width; x += 2, a += 8, b += 8) {
      auto luma = [](const uint8_t* p) { return static_cast<uint8_t>((16 * 65536 + 32768 + 11966 * p[2] + 40254 * p[1] + 4064 * p[0]) >> 16); };
      ya[x] = luma(a), ya[x + 1] = luma(a + 4);
      yb[x] = luma(b), yb[x + 1] = luma(b + 4);
      const int bl = (a[0] + a[4] + b[0] + b[4]) >> 2, gr = (a[1] + a[5] + b[1] + b[5]) >> 2, re = (a[2] + a[6] + b[2] + b[6]) >> 2;
      uv[x] = static_cast<uint8_t>((128 * 65536 + 32768 - 6596 * re - 22189 * gr + 28784 * bl) >> 16);
      uv[x + 1] = static_cast<uint8_t>((128 * 65536 + 32768 + 28784 * re - 26145 * gr - 2639 * bl) >> 16);
    }
  }
}

struct ConvertJob {
  const uint8_t* src;
  uint8_t* dst;
  uint32_t stride, width, height, band;
};

void CALLBACK convertBand(PTP_CALLBACK_INSTANCE, void* context, PTP_WORK) {
  auto* job = static_cast<std::pair<const ConvertJob*, std::atomic<uint32_t>>*>(context);
  const ConvertJob& j = *job->first;
  const uint32_t from = job->second.fetch_add(j.band);
  if (from < j.height) toNv12(j.src, j.stride, j.width, j.height, j.dst, from, from + j.band < j.height ? from + j.band : j.height);
}

void convert(const ConvertJob& j) {
  std::pair<const ConvertJob*, std::atomic<uint32_t>> context;
  context.first = &j;
  context.second = 0;
  PTP_WORK work = CreateThreadpoolWork(convertBand, &context, nullptr);
  for (uint32_t y = 0; y < j.height; y += j.band) SubmitThreadpoolWork(work);
  WaitForThreadpoolWorkCallbacks(work, FALSE);
  CloseThreadpoolWork(work);
}

struct Writer {
  ComPtr<IMFSinkWriter> sink;
  DWORD video = 0, audio = 0;
  std::mutex mutex;  // the audio thread writes too

  HRESULT open(const std::filesystem::path& file, uint32_t width, uint32_t height, int fps, int megabits, bool withAudio) {
    ComPtr<IMFAttributes> attributes;
    HRESULT hr = MFCreateAttributes(&attributes, 2);
    if (FAILED(hr)) return hr;
    attributes->SetUINT32(MF_READWRITE_ENABLE_HARDWARE_TRANSFORMS, TRUE);
    attributes->SetUINT32(MF_SINK_WRITER_DISABLE_THROTTLING, TRUE);
    if (FAILED(hr = MFCreateSinkWriterFromURL(file.c_str(), nullptr, attributes.Get(), &sink))) return hr;

    auto type = [&](const GUID& format, ComPtr<IMFMediaType>& t) {
      MFCreateMediaType(&t);
      t->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
      t->SetGUID(MF_MT_SUBTYPE, format);
      t->SetUINT32(MF_MT_INTERLACE_MODE, MFVideoInterlace_Progressive);
      t->SetUINT32(MF_MT_YUV_MATRIX, MFVideoTransferMatrix_BT709);
      t->SetUINT32(MF_MT_VIDEO_PRIMARIES, MFVideoPrimaries_BT709);
      t->SetUINT32(MF_MT_TRANSFER_FUNCTION, MFVideoTransFunc_709);
      t->SetUINT32(MF_MT_VIDEO_NOMINAL_RANGE, MFNominalRange_16_235);
      MFSetAttributeSize(t.Get(), MF_MT_FRAME_SIZE, width, height);
      MFSetAttributeRatio(t.Get(), MF_MT_FRAME_RATE, fps, 1);
      MFSetAttributeRatio(t.Get(), MF_MT_PIXEL_ASPECT_RATIO, 1, 1);
    };
    ComPtr<IMFMediaType> out, in;
    type(MFVideoFormat_H264, out);
    out->SetUINT32(MF_MT_AVG_BITRATE, static_cast<UINT32>(megabits) * 1'000'000);
    out->SetUINT32(MF_MT_MPEG2_PROFILE, eAVEncH264VProfile_High);
    type(MFVideoFormat_NV12, in);
    in->SetUINT32(MF_MT_DEFAULT_STRIDE, width);
    if (FAILED(hr = sink->AddStream(out.Get(), &video)) || FAILED(hr = sink->SetInputMediaType(video, in.Get(), nullptr))) return hr;

    if (withAudio) {
      auto sound = [&](const GUID& format, ComPtr<IMFMediaType>& t) {
        MFCreateMediaType(&t);
        t->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Audio);
        t->SetGUID(MF_MT_SUBTYPE, format);
        t->SetUINT32(MF_MT_AUDIO_SAMPLES_PER_SECOND, kAudioRate);
        t->SetUINT32(MF_MT_AUDIO_NUM_CHANNELS, kAudioChannels);
        t->SetUINT32(MF_MT_AUDIO_BITS_PER_SAMPLE, 16);
      };
      ComPtr<IMFMediaType> aac, pcm;
      sound(MFAudioFormat_AAC, aac);
      aac->SetUINT32(MF_MT_AUDIO_AVG_BYTES_PER_SECOND, 24000);
      sound(MFAudioFormat_PCM, pcm);
      pcm->SetUINT32(MF_MT_AUDIO_BLOCK_ALIGNMENT, kAudioChannels * 2);
      pcm->SetUINT32(MF_MT_AUDIO_AVG_BYTES_PER_SECOND, kAudioRate * kAudioChannels * 2);
      if (FAILED(hr = sink->AddStream(aac.Get(), &audio)) || FAILED(hr = sink->SetInputMediaType(audio, pcm.Get(), nullptr))) return hr;
    }
    return sink->BeginWriting();
  }

  template <class Fill>
  HRESULT write(DWORD stream, DWORD bytes, LONGLONG time, LONGLONG duration, Fill fill) {
    ComPtr<IMFMediaBuffer> buffer;
    ComPtr<IMFSample> sample;
    HRESULT hr = MFCreateMemoryBuffer(bytes, &buffer);
    BYTE* to = nullptr;
    if (FAILED(hr) || FAILED(hr = buffer->Lock(&to, nullptr, nullptr))) return hr;
    const bool good = fill(to);
    buffer->Unlock();
    if (!good) return S_FALSE;
    buffer->SetCurrentLength(bytes);
    MFCreateSample(&sample);
    sample->AddBuffer(buffer.Get());
    sample->SetSampleTime(time);
    sample->SetSampleDuration(duration);
    std::lock_guard lock(mutex);
    return sink->WriteSample(stream, sample.Get());
  }
};

}  // namespace

bool savePng(const std::filesystem::path& file, const uint8_t* bgrx, uint32_t width, uint32_t height, uint32_t stride) {
  ComPtr<IWICImagingFactory> factory;
  ComPtr<IWICStream> stream;
  ComPtr<IWICBitmapEncoder> encoder;
  ComPtr<IWICBitmapFrameEncode> frame;
  ComPtr<IWICBitmap> bitmap;
  ComPtr<IWICFormatConverter> converter;
  return SUCCEEDED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory))) &&
         SUCCEEDED(factory->CreateBitmapFromMemory(width, height, GUID_WICPixelFormat32bppBGR, stride, stride * height, const_cast<BYTE*>(bgrx), &bitmap)) &&
         SUCCEEDED(factory->CreateFormatConverter(&converter)) &&
         SUCCEEDED(converter->Initialize(bitmap.Get(), GUID_WICPixelFormat24bppBGR, WICBitmapDitherTypeNone, nullptr, 0, WICBitmapPaletteTypeCustom)) &&
         SUCCEEDED(factory->CreateStream(&stream)) && SUCCEEDED(stream->InitializeFromFilename(file.c_str(), GENERIC_WRITE)) &&
         SUCCEEDED(factory->CreateEncoder(GUID_ContainerFormatPng, nullptr, &encoder)) &&
         SUCCEEDED(encoder->Initialize(stream.Get(), WICBitmapEncoderNoCache)) && SUCCEEDED(encoder->CreateNewFrame(&frame, nullptr)) &&
         SUCCEEDED(frame->Initialize(nullptr)) && SUCCEEDED(frame->WriteSource(converter.Get(), nullptr)) && SUCCEEDED(frame->Commit()) &&
         SUCCEEDED(encoder->Commit());
}

void saveShot(const std::string& reply, const std::filesystem::path& file, Report report) {
  std::thread([=] {
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    {
      Frames frames;
      std::string why;
      if (!frames.open(reply, why)) report(false, "Screenshot failed: " + why);
      else if (!frames.header()->written && WaitForSingleObject(frames.event, 5000) != WAIT_OBJECT_0) report(false, "Screenshot failed: the game drew nothing in 5 seconds");
      else if (!savePng(file, frames.pixels(1), frames.width, frames.height, frames.stride)) report(false, "Screenshot failed: cannot write " + file.string());
      else report(true, "Screenshot " + std::to_string(frames.width) + " x " + std::to_string(frames.height) + ": " + file.filename().string());
    }
    CoUninitialize();
  }).detach();
}

void Recorder::start(const std::string& reply, const std::filesystem::path& file, int fps, int megabits, DWORD audioPid, Report report) {
  stop();
  stop_ = false;
  active_ = true;
  seconds_ = 0;
  frames_ = dropped_ = 0;
  thread_ = std::thread([=, this] {
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    MFStartup(MF_VERSION, MFSTARTUP_LITE);
    run(reply, file, fps, megabits, audioPid, report);
    MFShutdown();
    CoUninitialize();
    active_ = false;
  });
}

void Recorder::stop() {
  stop_ = true;
  if (thread_.joinable()) thread_.join();
}

void Recorder::run(std::string reply, std::filesystem::path file, int fps, int megabits, DWORD audioPid, Report report) {
  Frames frames;
  std::string why;
  if (!frames.open(reply, why)) return report(false, "Recording failed: " + why);

  LARGE_INTEGER freq;
  QueryPerformanceFrequency(&freq);
  auto toMf = [&](int64_t ticks) { return static_cast<LONGLONG>(static_cast<double>(ticks) * 1e7 / static_cast<double>(freq.QuadPart)); };

  Writer writer;
  ProcessAudio audio;
  std::atomic<int64_t> origin{0};  // when the first frame was presented: time 0 of the clip
  // Audio is laid out by its own sample count, and filled with silence when the game plays nothing.
  LONGLONG audioFrames = 0;
  auto onAudio = [&](const int16_t* data, uint32_t count) {
    const int64_t zero = origin;
    if (!zero) return;
    auto put = [&](const int16_t* from, uint32_t n) {
      writer.write(writer.audio, n * kAudioChannels * 2, audioFrames * 10'000'000 / kAudioRate, static_cast<LONGLONG>(n) * 10'000'000 / kAudioRate, [&](BYTE* to) {
        if (from) memcpy(to, from, n * kAudioChannels * 2);
        else memset(to, 0, n * kAudioChannels * 2);
        return true;
      });
      audioFrames += n;
    };
    const LONGLONG due = toMf(qpc() - zero) * kAudioRate / 10'000'000 - count;
    if (due - audioFrames > kAudioRate / 10) put(nullptr, static_cast<uint32_t>(due - audioFrames));
    put(data, count);
  };
  // Audio is asked for first: without it the file gets no audio stream at all.
  bool withAudio = false;
  if (audioPid) withAudio = audio.start(audioPid, onAudio, why);
  const std::string audioNote = audioPid && !withAudio ? " (" + why + ")" : "";

  HRESULT hr = writer.open(file, frames.width, frames.height, fps, megabits, withAudio);
  if (FAILED(hr)) {
    audio.stop();
    return report(false, "Recording failed: no H.264 encoder for " + std::to_string(frames.width) + " x " + std::to_string(frames.height) + " (" + hex(hr) + ")");
  }

  const DWORD bytes = frames.width * frames.height * 3 / 2;
  const LONGLONG duration = 10'000'000 / fps;
  int64_t last = 0;
  LONGLONG lastTime = -1;
  while (!stop_ && SUCCEEDED(hr)) {
    if (WaitForSingleObject(frames.event, 200) != WAIT_OBJECT_0) continue;
    const int64_t newest = frames.header()->written;
    if (newest <= last) continue;
    // Behind by more than the ring holds: the rest is gone.
    int64_t seq = last + 1;
    const int64_t oldest = newest - static_cast<int64_t>(frames.slots) + 2;
    if (seq < oldest) seq = oldest < newest ? oldest : newest;
    for (; seq <= newest && SUCCEEDED(hr); ++seq) {
      const FrameSlot& slot = frames.header()->slot[seq % frames.slots];
      const int64_t when = slot.qpc;
      if (!origin) origin = when;
      const LONGLONG time = toMf(when - origin);
      if (time <= lastTime) continue;
      hr = writer.write(writer.video, bytes, time, duration, [&](BYTE* to) {
        const uint32_t band = (frames.height / 8 + 2) & ~1u;
        convert({frames.pixels(seq), to, frames.stride, frames.width, frames.height, band});
        return slot.sequence == seq;  // not overwritten meanwhile
      });
      if (hr == S_OK) {
        if (last && seq > last + 1) dropped_ += static_cast<uint32_t>(seq - last - 1);
        last = seq;
        lastTime = time;
        ++frames_;
        seconds_ = static_cast<double>(time) / 1e7;
      }
    }
  }
  audio.stop();
  const HRESULT done = frames_ ? writer.sink->Finalize() : E_FAIL;
  if (FAILED(hr) || FAILED(done)) return report(false, "Recording failed (" + hex(FAILED(hr) ? hr : done) + "): " + file.filename().string());
  char text[160];
  snprintf(text, sizeof text, "%u x %u, %.1f s, %u frames, %u dropped", frames.width, frames.height, seconds_.load(), frames_.load(), dropped_.load());
  report(true, "Clip " + std::string(text) + audioNote + ": " + file.filename().string());
}

}  // namespace dk
