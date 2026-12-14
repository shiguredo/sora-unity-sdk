#include "unity_context.h"

#if defined(SORA_UNITY_SDK_ANDROID)
#include <android/log.h>
#endif

#include <cstdio>
#include <mutex>
#include <utility>

// webrtc
#include "rtc_base/logging.h"

namespace sora_unity_sdk {

// JNI_OnLoad と Init の両方から呼ばれるため、std::call_once で
// InitializeLogging() を 1 回だけ実行する。
void InitializeWebRtcLogging() {
  static std::once_flag once;
  std::call_once(once, [] {
    webrtc::LoggingConfig config;
#if defined(SORA_UNITY_SDK_WINDOWS) || defined(SORA_UNITY_SDK_MACOS) || \
    defined(SORA_UNITY_SDK_UBUNTU)
    // デスクトップはファイル出力のみを利用するため、デバッグ出力を無効にする。
    config.set_debug_severity(webrtc::LS_NONE);
#elif defined(SORA_UNITY_SDK_ANDROID) || defined(SORA_UNITY_SDK_IOS)
    // モバイルは各プラットフォームのログ出力を利用する。
    config.set_debug_severity(webrtc::LS_INFO);
#endif
    config.set_log_timestamp(true);
    config.set_log_thread(true);

    if (!webrtc::InitializeLogging(std::move(config))) {
      // 既に初期化済みの場合は設定を反映できない。
      // 既存の設定によっては RTC_LOG が出力されないため、直接出力する。
#if defined(SORA_UNITY_SDK_ANDROID)
      // Android は stderr が logcat に出ないため、直接 logcat に出力する。
      __android_log_print(ANDROID_LOG_WARN, "SoraUnitySdk",
                          "WebRTC logging is already initialized; "
                          "logging settings were not applied");
#else
      std::fprintf(stderr,
                   "WebRTC logging is already initialized; "
                   "logging settings were not applied\n");
#endif
    }
  });
}

void UnityContext::OnGraphicsDeviceEventStatic(
    UnityGfxDeviceEventType eventType) {
  Instance().OnGraphicsDeviceEvent(eventType);
}

std::string UnityGfxRendererToString(UnityGfxRenderer renderer) {
  switch (renderer) {
    case kUnityGfxRendererD3D11:
      return "kUnityGfxRendererD3D11";
    case kUnityGfxRendererNull:
      return "kUnityGfxRendererNull";
    case kUnityGfxRendererOpenGLES30:
      return "kUnityGfxRendererOpenGLES30";
    case kUnityGfxRendererPS4:
      return "kUnityGfxRendererPS4";
    case kUnityGfxRendererXboxOne:
      return "kUnityGfxRendererXboxOne";
    case kUnityGfxRendererMetal:
      return "kUnityGfxRendererMetal";
    case kUnityGfxRendererOpenGLCore:
      return "kUnityGfxRendererOpenGLCore";
    case kUnityGfxRendererD3D12:
      return "kUnityGfxRendererD3D12";
    case kUnityGfxRendererVulkan:
      return "kUnityGfxRendererVulkan";
    case kUnityGfxRendererNvn:
      return "kUnityGfxRendererNvn";
    case kUnityGfxRendererXboxOneD3D12:
      return "kUnityGfxRendererXboxOneD3D12";
    case kUnityGfxRendererGameCoreXboxOne:
      return "kUnityGfxRendererGameCoreXboxOne";
    case kUnityGfxRendererGameCoreXboxSeries:
      return "kUnityGfxRendererGameCoreXboxSeries";
    case kUnityGfxRendererPS5:
      return "kUnityGfxRendererPS5";
    case kUnityGfxRendererPS5NGGC:
      return "kUnityGfxRendererPS5NGGC";
    default:
      return "Unknown";
  }
}

void UnityContext::OnGraphicsDeviceEvent(UnityGfxDeviceEventType eventType) {
  switch (eventType) {
    case kUnityGfxDeviceEventInitialize: {
      graphics_ = ifs_->Get<IUnityGraphics>();
      auto renderer_type = graphics_->GetRenderer();
      RTC_LOG(LS_INFO) << "Renderer Type is "
                       << UnityGfxRendererToString(renderer_type);
#ifdef SORA_UNITY_SDK_WINDOWS
      if (renderer_type == kUnityGfxRendererD3D11) {
        d3d11_device_ = ifs_->Get<IUnityGraphicsD3D11>()->GetDevice();
        d3d11_device_->GetImmediateContext(&d3d11_device_context_);
      }
      if (renderer_type == kUnityGfxRendererD3D12) {
        d3d12_device_ = ifs_->Get<IUnityGraphicsD3D12v4>()->GetDevice();
        d3d12_command_queue_ =
            ifs_->Get<IUnityGraphicsD3D12v4>()->GetCommandQueue();
      }
#endif
      break;
    }
    case kUnityGfxDeviceEventShutdown:
#ifdef SORA_UNITY_SDK_WINDOWS
      if (d3d11_device_context_ != nullptr) {
        d3d11_device_context_->Release();
        d3d11_device_context_ = nullptr;
      }
      d3d11_device_ = nullptr;
      d3d12_device_ = nullptr;
#endif

      if (graphics_ != nullptr) {
        graphics_->UnregisterDeviceEventCallback(OnGraphicsDeviceEventStatic);
        graphics_ = nullptr;
      }
      break;
    case kUnityGfxDeviceEventBeforeReset:
      break;
    case kUnityGfxDeviceEventAfterReset:
      break;
  };
}

UnityContext& UnityContext::Instance() {
  static UnityContext instance;
  return instance;
}

bool UnityContext::IsInitialized() {
  std::lock_guard<std::mutex> guard(mutex_);
  if (ifs_ == nullptr || graphics_ == nullptr) {
    return false;
  }
  // kUnityGfxDeviceEventInitialize さえ呼ばれていれば初期化済みとみなす。
  // 未対応のレンダリングタイプだった場合は Unity カメラキャプチャが動作しないが
  // それ以外の機能は使えるので許容する。
  return true;
}

void UnityContext::Init(IUnityInterfaces* ifs) {
  std::lock_guard<std::mutex> guard(mutex_);

  InitializeWebRtcLogging();

#if defined(SORA_UNITY_SDK_WINDOWS) || defined(SORA_UNITY_SDK_MACOS) || \
    defined(SORA_UNITY_SDK_UBUNTU)
  const size_t kDefaultMaxLogFileSize = 10 * 1024 * 1024;

  log_sink_.reset(new webrtc::FileRotatingLogSink("./", "webrtc_logs",
                                                  kDefaultMaxLogFileSize, 10));
  if (!log_sink_->Init()) {
    RTC_LOG(LS_ERROR) << __FUNCTION__ << ": Failed to open log file";
    log_sink_.reset();
    return;
  }
  log_sink_->DisableBuffering();

  // AddLogToStream() / RemoveLogToStream() はどちらも deprecated だが、
  // LoggingConfig::AddSink() で追加した sink は削除できず、
  // 削除可能な sink を追加する代替 API も無いため、この API を利用する。
  // m160 の RemoveLogToStream() は legacy streams_ から sink を解除する。
  // deprecation メッセージは AddSink() で追加した sink の削除を指す。
  // libwebrtc 更新時はこの挙動が維持されるか確認する。
  webrtc::LogMessage::AddLogToStream(log_sink_.get(), webrtc::LS_INFO);

  RTC_LOG(LS_INFO) << "Log initialized";
#endif

  ifs_ = ifs;
  OnGraphicsDeviceEvent(kUnityGfxDeviceEventInitialize);
}

void UnityContext::Shutdown() {
  std::lock_guard<std::mutex> guard(mutex_);
  OnGraphicsDeviceEvent(kUnityGfxDeviceEventShutdown);
  ifs_ = nullptr;

  RTC_LOG(LS_INFO) << "Log uninitialized";

  // デスクトップで AddLogToStream() が追加した sink を解除する。
  // モバイルでは sink を追加せず、デスクトップでも Init() の sink 初期化に
  // 失敗した場合は log_sink_ が null のまま。
  if (log_sink_ != nullptr) {
    webrtc::LogMessage::RemoveLogToStream(log_sink_.get());
    log_sink_.reset();
  }
}

IUnityInterfaces* UnityContext::GetInterfaces() {
  return ifs_;
}

#ifdef SORA_UNITY_SDK_WINDOWS
ID3D11Device* UnityContext::GetD3D11Device() {
  std::lock_guard<std::mutex> guard(mutex_);
  return d3d11_device_;
}

ID3D11DeviceContext* UnityContext::GetD3D11DeviceContext() {
  std::lock_guard<std::mutex> guard(mutex_);
  return d3d11_device_context_;
}

ID3D12Device* UnityContext::GetD3D12Device() {
  std::lock_guard<std::mutex> guard(mutex_);
  return d3d12_device_;
}

ID3D12CommandQueue* UnityContext::GetD3D12CommandQueue() {
  std::lock_guard<std::mutex> guard(mutex_);
  return d3d12_command_queue_;
}
#endif

}  // namespace sora_unity_sdk
