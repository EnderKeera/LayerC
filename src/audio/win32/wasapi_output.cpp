// WASAPI shared mode, event-driven. The stream is activated on the default
// render interface instead of one device, so Windows moves it by itself when
// the user picks another output. mmdevapi.dll is loaded on the first open():
// a process without sound cues never loads any audio library.

#include "layerc/audio/audio_output.hpp"
#include "layerc/platform/win32_handle.hpp"
#include "sleep_watch.hpp"

#include <windows.h>
#include <audioclient.h>
#include <mmdeviceapi.h>
#include <objbase.h>
#include <realtimeapiset.h>
#include <wrl/client.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <new>
#include <vector>

namespace layerc::audio {
namespace {

using Microsoft::WRL::ComPtr;
using platform::OwnedHandle;

// DEVINTERFACE_AUDIO_RENDER.
constexpr wchar_t default_render_interface[] = L"{E6327CAD-DCEC-4949-AE8A-991E976A79D2}";
constexpr REFERENCE_TIME buffer_time = 30 * 10'000;
constexpr WORD channels = 2;
constexpr std::uint32_t usual_rate = 48'000;
constexpr std::uint32_t highest_rate = 96'000;

using ActivateFunction = decltype(&ActivateAudioInterfaceAsync);

// Null when this Windows cannot activate audio interfaces. Stays loaded.
[[nodiscard]] ActivateFunction activate_function() noexcept {
  static const auto function = []() noexcept -> ActivateFunction {
    const auto library = LoadLibraryExW(L"mmdevapi.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (library == nullptr) return nullptr;
    return reinterpret_cast<ActivateFunction>(
        reinterpret_cast<void *>(GetProcAddress(library, "ActivateAudioInterfaceAsync")));
  }();
  return function;
}

[[nodiscard]] std::string_view fault_reason(const HRESULT result) noexcept {
  switch (result) {
  case AUDCLNT_E_DEVICE_IN_USE:
  case AUDCLNT_E_EXCLUSIVE_MODE_NOT_ALLOWED:
    return "audio_device_in_use";
  case AUDCLNT_E_DEVICE_INVALIDATED:
  case AUDCLNT_E_RESOURCES_INVALIDATED:
    return "audio_device_lost";
  case HRESULT_FROM_WIN32(ERROR_NOT_FOUND):
  case HRESULT_FROM_WIN32(ERROR_FILE_NOT_FOUND):
    return "audio_device_missing";
  case AUDCLNT_E_SERVICE_NOT_RUNNING:
    return "audio_service_not_running";
  case E_ACCESSDENIED:
    return "audio_access_denied";
  default:
    return "audio_device_failed";
  }
}

// Owned by the audio thread and by Windows together: an activation that takes
// too long is abandoned, and still finds its handler when it completes.
class Activation final : public IActivateAudioInterfaceCompletionHandler, public IAgileObject {
public:
  Activation() noexcept : completed_(CreateEventW(nullptr, TRUE, FALSE, nullptr)) {}

  [[nodiscard]] HANDLE completed() const noexcept { return completed_.get(); }

  // After completed() is set.
  [[nodiscard]] HRESULT client(ComPtr<IAudioClient> &out) const noexcept {
    if (FAILED(result_)) return result_;
    return interface_ ? interface_.As(&out) : E_NOINTERFACE;
  }

  HRESULT STDMETHODCALLTYPE
  ActivateCompleted(IActivateAudioInterfaceAsyncOperation *const operation) override {
    HRESULT activated = E_FAIL;
    const auto read = operation->GetActivateResult(&activated, interface_.GetAddressOf());
    result_ = FAILED(read) ? read : activated;
    SetEvent(completed_.get());
    return S_OK;
  }

  HRESULT STDMETHODCALLTYPE QueryInterface(REFIID id, void **const out) override {
    if (out == nullptr) return E_POINTER;
    if (id == __uuidof(IUnknown) || id == __uuidof(IActivateAudioInterfaceCompletionHandler)) {
      *out = static_cast<IActivateAudioInterfaceCompletionHandler *>(this);
    } else if (id == __uuidof(IAgileObject)) {
      *out = static_cast<IAgileObject *>(this);
    } else {
      *out = nullptr;
      return E_NOINTERFACE;
    }
    AddRef();
    return S_OK;
  }
  ULONG STDMETHODCALLTYPE AddRef() override { return ++references_; }
  ULONG STDMETHODCALLTYPE Release() override {
    const auto left = --references_;
    if (left == 0) delete this;
    return left;
  }

private:
  ~Activation() = default;

  std::atomic<ULONG> references_{1};
  OwnedHandle completed_;
  HRESULT result_{E_PENDING};
  ComPtr<IUnknown> interface_;
};

class WasapiOutput final : public AudioOutput {
public:
  WasapiOutput() noexcept
      : wake_(CreateEventW(nullptr, FALSE, FALSE, nullptr)),
        buffer_ready_(CreateEventW(nullptr, FALSE, FALSE, nullptr)) {}
  // The audio thread closed the stream before it ended.
  ~WasapiOutput() override = default;

  void wake() noexcept override { SetEvent(wake_.get()); }

  std::optional<AudioFault> open() noexcept override {
    close();
    const auto activate = activate_function();
    if (activate == nullptr) return AudioFault{"audio_not_supported", true};
    if (!wake_.valid() || !buffer_ready_.valid()) return AudioFault{"audio_device_failed"};
    if (!com_) {
      const auto result = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
      if (FAILED(result)) return AudioFault{fault_reason(result)};
      com_ = true;
    }
    activation_.Attach(new (std::nothrow) Activation);
    if (!activation_ || activation_->completed() == nullptr) {
      close();
      return AudioFault{"audio_device_failed"};
    }
    ComPtr<IActivateAudioInterfaceAsyncOperation> operation;
    const auto result = activate(default_render_interface, __uuidof(IAudioClient), nullptr,
                                 activation_.Get(), &operation);
    if (FAILED(result)) {
      activation_.Reset();
      close();
      return AudioFault{fault_reason(result)};
    }
    return std::nullopt;
  }

  AudioEvent wait(const core::Milliseconds timeout) noexcept override {
    const HANDLE stream_event = activation_ ? activation_->completed()
                                : client_   ? buffer_ready_.get()
                                            : nullptr;
    const std::array<HANDLE, 2> handles{wake_.get(), stream_event};
    const DWORD count = stream_event == nullptr ? 1 : 2;
    const auto limit = std::clamp<core::Milliseconds::rep>(timeout.count(), 0, INFINITE - 1);
    const auto signaled =
        WaitForMultipleObjects(count, handles.data(), FALSE, static_cast<DWORD>(limit));
    if (slept()) return AudioEvent::resumed;
    if (signaled == WAIT_FAILED) {
      // Never spin on a broken handle.
      Sleep(static_cast<DWORD>(std::min<core::Milliseconds::rep>(limit, 100)));
      return lose("audio_device_failed");
    }
    if (signaled != WAIT_OBJECT_0 + 1) return AudioEvent::none;
    if (!activation_) return AudioEvent::ready;
    ComPtr<IAudioClient> client;
    auto result = activation_->client(client);
    activation_.Reset();
    if (SUCCEEDED(result)) result = start(client.Get());
    if (FAILED(result)) return lose(fault_reason(result));
    client_ = std::move(client);
    // The first buffer event says that the stream runs.
    return AudioEvent::none;
  }

  std::uint32_t sample_rate() const noexcept override { return rate_; }

  std::optional<AudioSpace> space(const core::TimePoint now) noexcept override {
    UINT32 padding{};
    if (const auto result = client_->GetCurrentPadding(&padding); FAILED(result)) {
      lose(fault_reason(result));
      return std::nullopt;
    }
    pending_ = capacity_ - std::min(padding, capacity_);
    if (pending_ == 0) return AudioSpace{};
    if (const auto result = render_->GetBuffer(pending_, &target_); FAILED(result)) {
      lose(fault_reason(result));
      return std::nullopt;
    }
    const auto queued = std::chrono::nanoseconds(1'000'000'000LL * padding / rate_);
    return AudioSpace{
        .frames = std::span(mono_).first(pending_),
        .first = now + std::chrono::duration_cast<core::TimePoint::duration>(queued + latency_)};
  }

  bool submit() noexcept override {
    auto *const samples = reinterpret_cast<float *>(target_);
    for (std::size_t frame{}; frame < pending_; ++frame)
      std::fill_n(samples + frame * channels, channels, mono_[frame]);
    const auto result = render_->ReleaseBuffer(pending_, 0);
    if (FAILED(result)) lose(fault_reason(result));
    return SUCCEEDED(result);
  }

  std::string_view fault() const noexcept override { return fault_; }

  void close() noexcept override {
    if (client_) {
      client_->Stop();
      SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_NORMAL);
    }
    render_.Reset();
    client_.Reset();
    std::vector<float>().swap(mono_);
    ResetEvent(buffer_ready_.get());
    // An activation still running needs this thread's COM apartment.
    const bool abandoned =
        activation_ && WaitForSingleObject(activation_->completed(), 0) != WAIT_OBJECT_0;
    activation_.Reset();
    if (com_ && !abandoned) {
      CoUninitialize();
      com_ = false;
    }
  }

private:
  AudioEvent lose(const std::string_view reason) noexcept {
    fault_ = reason;
    return AudioEvent::lost;
  }

  [[nodiscard]] bool slept() noexcept {
    ULONGLONG awake{};
    // Counted in 100 ns, without the time spent asleep.
    if (!QueryUnbiasedInterruptTime(&awake)) return false;
    return sleep_watch_.resumed(std::chrono::duration_cast<core::Milliseconds>(
                                    core::MonotonicClock::now().time_since_epoch()),
                                core::Milliseconds(static_cast<std::int64_t>(awake / 10'000U)));
  }

  [[nodiscard]] HRESULT start(IAudioClient *const client) noexcept {
    rate_ = usual_rate;
    WAVEFORMATEX *mix{};
    if (SUCCEEDED(client->GetMixFormat(&mix)) && mix != nullptr) {
      if (mix->nSamplesPerSec >= 8'000 && mix->nSamplesPerSec <= highest_rate)
        rate_ = mix->nSamplesPerSec;
      CoTaskMemFree(mix);
    }
    WAVEFORMATEX format{};
    format.wFormatTag = WAVE_FORMAT_IEEE_FLOAT;
    format.nChannels = channels;
    format.nSamplesPerSec = rate_;
    format.wBitsPerSample = 32;
    format.nBlockAlign = static_cast<WORD>(channels * sizeof(float));
    format.nAvgBytesPerSec = rate_ * format.nBlockAlign;
    // Windows converts to whatever layout the device uses.
    constexpr DWORD flags = AUDCLNT_STREAMFLAGS_EVENTCALLBACK | AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM |
                            AUDCLNT_STREAMFLAGS_SRC_DEFAULT_QUALITY;
    auto result =
        client->Initialize(AUDCLNT_SHAREMODE_SHARED, flags, buffer_time, 0, &format, nullptr);
    if (SUCCEEDED(result)) result = client->SetEventHandle(buffer_ready_.get());
    if (SUCCEEDED(result)) result = client->GetBufferSize(&capacity_);
    if (SUCCEEDED(result)) result = client->GetService(IID_PPV_ARGS(&render_));
    if (FAILED(result)) return result;
    REFERENCE_TIME latency{};
    if (FAILED(client->GetStreamLatency(&latency))) latency = 0;
    latency_ = std::chrono::nanoseconds(std::clamp<REFERENCE_TIME>(latency, 0, 5'000'000) * 100);
    try {
      mono_.assign(capacity_, 0.0F);
    } catch (const std::bad_alloc &) {
      return E_OUTOFMEMORY;
    }
    // Silence first, or the device starts on an empty buffer.
    BYTE *silence{};
    result = render_->GetBuffer(capacity_, &silence);
    if (SUCCEEDED(result)) result = render_->ReleaseBuffer(capacity_, AUDCLNT_BUFFERFLAGS_SILENT);
    if (SUCCEEDED(result)) result = client->Start();
    if (SUCCEEDED(result)) SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_HIGHEST);
    return result;
  }

  OwnedHandle wake_;
  OwnedHandle buffer_ready_;
  ComPtr<Activation> activation_;
  ComPtr<IAudioClient> client_;
  ComPtr<IAudioRenderClient> render_;
  std::vector<float> mono_;
  BYTE *target_{};
  UINT32 capacity_{};
  UINT32 pending_{};
  std::uint32_t rate_{usual_rate};
  std::chrono::nanoseconds latency_{};
  std::string_view fault_;
  SleepWatch sleep_watch_;
  bool com_{};
};

} // namespace

std::unique_ptr<AudioOutput> make_audio_output() { return std::make_unique<WasapiOutput>(); }

std::string_view audio_unavailable_reason() noexcept { return {}; }

} // namespace layerc::audio
