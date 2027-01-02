#include "audio.h"

#include <audioclient.h>
#include <audioclientactivationparams.h>
#include <audiopolicy.h>
#include <mmdeviceapi.h>
#include <wrl/client.h>
#include <wrl/implements.h>

#include <cstdio>

using Microsoft::WRL::ComPtr;

namespace dk {

bool muteProcess(DWORD pid, bool mute) {
  ComPtr<IMMDeviceEnumerator> devices;
  ComPtr<IMMDeviceCollection> list;
  if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(&devices))) ||
      FAILED(devices->EnumAudioEndpoints(eRender, DEVICE_STATE_ACTIVE, &list)))
    return false;
  bool found = false;
  UINT n = 0;
  list->GetCount(&n);
  for (UINT d = 0; d < n; ++d) {
    ComPtr<IMMDevice> device;
    ComPtr<IAudioSessionManager2> manager;
    ComPtr<IAudioSessionEnumerator> sessions;
    if (FAILED(list->Item(d, &device)) ||
        FAILED(device->Activate(__uuidof(IAudioSessionManager2), CLSCTX_ALL, nullptr, reinterpret_cast<void**>(manager.GetAddressOf()))) ||
        FAILED(manager->GetSessionEnumerator(&sessions)))
      continue;
    int count = 0;
    sessions->GetCount(&count);
    for (int i = 0; i < count; ++i) {
      ComPtr<IAudioSessionControl> control;
      ComPtr<IAudioSessionControl2> control2;
      ComPtr<ISimpleAudioVolume> volume;
      DWORD owner = 0;
      if (FAILED(sessions->GetSession(i, &control)) || FAILED(control.As(&control2)) || FAILED(control2->GetProcessId(&owner)) || owner != pid) continue;
      if (SUCCEEDED(control.As(&volume)) && SUCCEEDED(volume->SetMute(mute, nullptr))) found = true;
    }
  }
  return found;
}

namespace {

class Activated : public Microsoft::WRL::RuntimeClass<Microsoft::WRL::RuntimeClassFlags<Microsoft::WRL::ClassicCom>, Microsoft::WRL::FtmBase,
                                                      IActivateAudioInterfaceCompletionHandler> {
 public:
  HANDLE done = CreateEventW(nullptr, FALSE, FALSE, nullptr);
  ~Activated() { CloseHandle(done); }
  STDMETHOD(ActivateCompleted)(IActivateAudioInterfaceAsyncOperation*) override {
    SetEvent(done);
    return S_OK;
  }
};

}  // namespace

bool ProcessAudio::start(DWORD pid, Data data, std::string& why) {
  stop();
  stop_ = false;
  HANDLE ready = CreateEventW(nullptr, TRUE, FALSE, nullptr);
  HRESULT result = E_FAIL;
  thread_ = std::thread([&, pid, data, ready] { run(pid, data, ready, &result); });
  WaitForSingleObject(ready, INFINITE);
  CloseHandle(ready);
  if (SUCCEEDED(result)) return true;
  char text[64];
  snprintf(text, sizeof text, "no game audio (%08lX)", static_cast<unsigned long>(result));
  why = text;
  stop();
  return false;
}

void ProcessAudio::stop() {
  stop_ = true;
  if (thread_.joinable()) thread_.join();
}

void ProcessAudio::run(DWORD pid, Data data, HANDLE ready, HRESULT* result) {
  CoInitializeEx(nullptr, COINIT_MULTITHREADED);
  {
    AUDIOCLIENT_ACTIVATION_PARAMS params{};
    params.ActivationType = AUDIOCLIENT_ACTIVATION_TYPE_PROCESS_LOOPBACK;
    params.ProcessLoopbackParams.TargetProcessId = pid;
    params.ProcessLoopbackParams.ProcessLoopbackMode = PROCESS_LOOPBACK_MODE_INCLUDE_TARGET_PROCESS_TREE;
    PROPVARIANT prop{};
    prop.vt = VT_BLOB;
    prop.blob.cbSize = sizeof params;
    prop.blob.pBlobData = reinterpret_cast<BYTE*>(&params);

    WAVEFORMATEX format{WAVE_FORMAT_PCM, kAudioChannels, kAudioRate, kAudioRate * kAudioChannels * 2, kAudioChannels * 2, 16, 0};
    auto handler = Microsoft::WRL::Make<Activated>();
    ComPtr<IActivateAudioInterfaceAsyncOperation> operation;
    ComPtr<IUnknown> unknown;
    ComPtr<IAudioClient> client;
    ComPtr<IAudioCaptureClient> capture;
    HANDLE packet = CreateEventW(nullptr, FALSE, FALSE, nullptr);

    HRESULT activated = E_FAIL;
    HRESULT hr = ActivateAudioInterfaceAsync(VIRTUAL_AUDIO_DEVICE_PROCESS_LOOPBACK, __uuidof(IAudioClient), &prop, handler.Get(), &operation);
    if (SUCCEEDED(hr)) hr = WaitForSingleObject(handler->done, 3000) == WAIT_OBJECT_0 ? S_OK : E_FAIL;
    if (SUCCEEDED(hr)) hr = operation->GetActivateResult(&activated, &unknown);
    if (SUCCEEDED(hr)) hr = activated;
    if (SUCCEEDED(hr)) hr = unknown.As(&client);
    if (SUCCEEDED(hr))
      hr = client->Initialize(AUDCLNT_SHAREMODE_SHARED, AUDCLNT_STREAMFLAGS_LOOPBACK | AUDCLNT_STREAMFLAGS_EVENTCALLBACK, 2'000'000, 0, &format, nullptr);
    if (SUCCEEDED(hr)) hr = client->SetEventHandle(packet);
    if (SUCCEEDED(hr)) hr = client->GetService(IID_PPV_ARGS(&capture));
    if (SUCCEEDED(hr)) hr = client->Start();
    *result = hr;
    SetEvent(ready);  // start() returns: nothing of its frame is used after this
    while (SUCCEEDED(hr) && !stop_) {
      WaitForSingleObject(packet, 100);
      UINT32 next = 0;
      while (SUCCEEDED(capture->GetNextPacketSize(&next)) && next) {
        BYTE* bytes = nullptr;
        UINT32 frames = 0;
        DWORD flags = 0;
        if (FAILED(capture->GetBuffer(&bytes, &frames, &flags, nullptr, nullptr))) break;
        data(flags & AUDCLNT_BUFFERFLAGS_SILENT ? nullptr : reinterpret_cast<const int16_t*>(bytes), frames);
        capture->ReleaseBuffer(frames);
      }
    }
    if (client && SUCCEEDED(hr)) client->Stop();
    CloseHandle(packet);
  }
  CoUninitialize();
}

}  // namespace dk
