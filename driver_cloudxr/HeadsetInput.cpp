// MIT License
//
// Copyright(c) 2026 jbeanexAI
//
// Permission is hereby granted, free of charge, to any person obtaining a copy
// of this software and associated documentation files (the "Software"), to deal
// in the Software without restriction, including without limitation the rights
// to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
// copies of the Software, and to permit persons to whom the Software is
// furnished to do so, subject to the following conditions:
//
// The above copyright notice and this permission notice shall be included in all
// copies or substantial portions of the Software.
//
// THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
// IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
// FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
// AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
// LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
// OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
// SOFTWARE.

#include "pch.h"

#include "HeadsetInput.h"
#include "Tracing.h"

using namespace driver;

namespace {
    // AVP Stream controller input message, version 1 (16 bytes):
    //   offset 0   4 bytes  magic "AVPI"
    //   offset 4   1 byte   version, 1
    //   offset 5   3 bytes  reserved, 0
    //   offset 8   4 bytes  left controller
    //   offset 12  4 bytes  right controller
    // Each controller:
    //   offset 0   1 byte   flags: 0x01 connected, 0x02 grip (L1/R1) touched, 0x04 Create (left) or Options (right)
    //                       pressed, 0x08 battery level valid, 0x10 charging
    //   offset 1   1 byte   battery level in percent, 0-100
    //   offset 2   2 bytes  reserved, 0
    // The headset app sends the whole state on every change and at least every 250 ms. A receiver takes version 1
    // messages of 16 bytes or more and ignores the bytes past 16; an incompatible change gets a new version.
    // Channel UUID 1C69691C-8282-4242-BD36-21949D1D0BA0. Its first three groups read the same byte-reversed, so the
    // RFC 4122 and Windows GUID byte orders give the same 16 bytes.
    constexpr XrUuidEXT k_ChannelUuid = {
        {0x1C, 0x69, 0x69, 0x1C, 0x82, 0x82, 0x42, 0x42, 0xBD, 0x36, 0x21, 0x94, 0x9D, 0x1D, 0x0B, 0xA0}};
    constexpr uint8_t k_MessageMagic[4] = {'A', 'V', 'P', 'I'};
    constexpr uint8_t k_MessageVersion = 1;
    constexpr uint32_t k_MessageSize = 16;
    constexpr uint32_t k_ControllerOffset = 8;
    constexpr uint32_t k_ControllerSize = 4;

    enum ControllerFlags : uint8_t {
        ControllerFlagConnected = 0x01,
        ControllerFlagGripTouched = 0x02,
        ControllerFlagMenuPressed = 0x04,
        ControllerFlagBatteryValid = 0x08,
        ControllerFlagCharging = 0x10,
    };

    constexpr std::chrono::milliseconds k_StaleTimeout{1000};
    constexpr std::chrono::milliseconds k_PollInterval{4};
    constexpr std::chrono::seconds k_RetryInterval{2};
    constexpr uint32_t k_MaxMessagesPerPoll = 64;

    class HeadsetInputChannel : public IHeadsetInputChannel {
      public:
        HeadsetInputChannel(xr::InstanceHandle& instance, XrSystemId systemId)
            : m_instance(instance), m_systemId(systemId) {
            TraceLocalActivity(local);
            TraceLoggingWriteStart(local, "HeadsetInputChannel_Ctor");

            const auto getProcAddr = [&](const char* name, auto& function) {
                return XR_SUCCEEDED(xrGetInstanceProcAddr(
                           m_instance.Get(), name, reinterpret_cast<PFN_xrVoidFunction*>(&function))) &&
                       function;
            };
            if (getProcAddr("xrCreateOpaqueDataChannelNV", m_xrCreateOpaqueDataChannelNV) &&
                getProcAddr("xrDestroyOpaqueDataChannelNV", m_xrDestroyOpaqueDataChannelNV) &&
                getProcAddr("xrGetOpaqueDataChannelStateNV", m_xrGetOpaqueDataChannelStateNV) &&
                getProcAddr("xrReceiveOpaqueDataChannelNV", m_xrReceiveOpaqueDataChannelNV) &&
                getProcAddr("xrShutdownOpaqueDataChannelNV", m_xrShutdownOpaqueDataChannelNV)) {
                // The runtime calls go over IPC, so they stay off the frame loop.
                m_thread = std::thread([this]() { ReceiveLoop(); });
            } else {
                DriverLog("Runtime does not export the opaque data channel functions");
            }

            TraceLoggingWriteStop(local, "HeadsetInputChannel_Ctor", TLArg(m_thread.joinable(), "Started"));
        }

        ~HeadsetInputChannel() override {
            TraceLocalActivity(local);
            TraceLoggingWriteStart(local, "HeadsetInputChannel_Dtor");

            m_isStopRequested = true;
            if (m_thread.joinable()) {
                m_thread.join();
            }

            TraceLoggingWriteStop(local, "HeadsetInputChannel_Dtor");
        }

        std::optional<std::array<HeadsetControllerInput, 2>> GetInput() const override {
            std::unique_lock lock(m_inputMutex);
            if (!m_lastMessageTime || std::chrono::steady_clock::now() - *m_lastMessageTime > k_StaleTimeout) {
                return {};
            }
            return m_input;
        }

      private:
        void ReceiveLoop() {
            std::vector<uint8_t> buffer(256);
            auto nextCreateTime = std::chrono::steady_clock::now();
            std::optional<XrOpaqueDataChannelStatusNV> lastStatus;

            while (!m_isStopRequested) {
                try {
                    if (m_channel == XR_NULL_HANDLE) {
                        if (std::chrono::steady_clock::now() >= nextCreateTime) {
                            nextCreateTime = std::chrono::steady_clock::now() + k_RetryInterval;
                            lastStatus.reset();
                            CreateChannel();
                        }
                    } else {
                        XrOpaqueDataChannelStateNV state = {XR_TYPE_OPAQUE_DATA_CHANNEL_STATE_NV};
                        const XrResult result = m_xrGetOpaqueDataChannelStateNV(m_channel, &state);
                        if (XR_FAILED(result)) {
                            LogError("Failed to query the headset input channel", result);
                            DestroyChannel();
                            nextCreateTime = std::chrono::steady_clock::now() + k_RetryInterval;
                        } else {
                            if (state.state != lastStatus) {
                                TraceLoggingWrite(
                                    TraceProvider, "HeadsetInputChannel_Status", TLArg((int)state.state, "Status"));
                                if (state.state == XR_OPAQUE_DATA_CHANNEL_STATUS_CONNECTED_NV) {
                                    DriverLog("Headset input channel connected");
                                } else if (lastStatus == XR_OPAQUE_DATA_CHANNEL_STATUS_CONNECTED_NV) {
                                    DriverLog("Headset input channel disconnected");
                                }
                                lastStatus = state.state;
                            }

                            if (state.state == XR_OPAQUE_DATA_CHANNEL_STATUS_CONNECTED_NV) {
                                ReceiveMessages(buffer);
                            } else if (state.state == XR_OPAQUE_DATA_CHANNEL_STATUS_DISCONNECTED_NV) {
                                // Disconnected is the channel's final state. Offer a new one for the app to open.
                                DestroyChannel();
                                nextCreateTime = std::chrono::steady_clock::now() + k_RetryInterval;
                            }
                        }
                    }
                } catch (const std::exception& ex) {
                    DriverLog("Error in the headset input channel: %s", ex.what());
                    DestroyChannel();
                    nextCreateTime = std::chrono::steady_clock::now() + k_RetryInterval;
                }

                std::this_thread::sleep_for(k_PollInterval);
            }

            DestroyChannel();
        }

        void CreateChannel() {
            XrOpaqueDataChannelCreateInfoNV createInfo = {XR_TYPE_OPAQUE_DATA_CHANNEL_CREATE_INFO_NV};
            createInfo.systemId = m_systemId;
            createInfo.uuid = k_ChannelUuid;
            const XrResult result = m_xrCreateOpaqueDataChannelNV(m_instance.Get(), &createInfo, &m_channel);
            if (XR_FAILED(result)) {
                m_channel = XR_NULL_HANDLE;
                LogError("Failed to create the headset input channel", result);
                return;
            }

            m_lastError = XR_SUCCESS;
            if (!m_hasCreatedChannel) {
                DriverLog("Created the headset input channel, waiting for the headset app to open it");
                m_hasCreatedChannel = true;
            }
        }

        void DestroyChannel() {
            if (m_channel != XR_NULL_HANDLE) {
                m_xrShutdownOpaqueDataChannelNV(m_channel);
                m_xrDestroyOpaqueDataChannelNV(m_channel);
                m_channel = XR_NULL_HANDLE;
            }
        }

        void ReceiveMessages(std::vector<uint8_t>& buffer) {
            for (uint32_t i = 0; i < k_MaxMessagesPerPoll; i++) {
                uint32_t size = 0;
                const XrResult result =
                    m_xrReceiveOpaqueDataChannelNV(m_channel, (uint32_t)buffer.size(), &size, buffer.data());
                if (result == XR_ERROR_SIZE_INSUFFICIENT && size > buffer.size()) {
                    buffer.resize(size);
                    continue;
                }
                if (result != XR_SUCCESS || !size) {
                    break;
                }

                OnMessage(buffer.data(), size);
            }
        }

        void OnMessage(const uint8_t* data, uint32_t size) {
            if (size < k_MessageSize || memcmp(data, k_MessageMagic, sizeof(k_MessageMagic)) ||
                data[4] != k_MessageVersion) {
                if (!m_hasLoggedUnknownMessage) {
                    DriverLog("Ignoring an unknown message on the headset input channel (%u bytes)", size);
                    m_hasLoggedUnknownMessage = true;
                }
                return;
            }

            std::array<HeadsetControllerInput, 2> input;
            for (uint32_t side = 0; side < 2; side++) {
                const uint8_t* controller = data + k_ControllerOffset + side * k_ControllerSize;
                const uint8_t flags = controller[0];
                input[side].isConnected = flags & ControllerFlagConnected;
                input[side].isGripTouched = flags & ControllerFlagGripTouched;
                input[side].isMenuPressed = flags & ControllerFlagMenuPressed;
                if (flags & ControllerFlagBatteryValid) {
                    input[side].batteryLevel = std::min(controller[1], (uint8_t)100) / 100.f;
                }
                input[side].isCharging = flags & ControllerFlagCharging;
            }
            TraceLoggingWrite(TraceProvider,
                              "HeadsetInputChannel_Message",
                              TLArg(size, "Size"),
                              TLArg(data[k_ControllerOffset], "LeftFlags"),
                              TLArg(data[k_ControllerOffset + k_ControllerSize], "RightFlags"));

            {
                std::unique_lock lock(m_inputMutex);
                m_input = input;
                m_lastMessageTime = std::chrono::steady_clock::now();
            }

            if (!m_hasReceivedMessage) {
                DriverLog("Receiving controller input from the headset app");
                m_hasReceivedMessage = true;
            }
        }

        void LogError(const char* message, XrResult result) {
            // Only log changes, since failures repeat on every retry.
            if (result != m_lastError) {
                DriverLog("%s: %s (%d)", message, xr::ToCString(result), result);
                m_lastError = result;
            }
        }

        xr::InstanceHandle& m_instance;
        const XrSystemId m_systemId;

        PFN_xrCreateOpaqueDataChannelNV m_xrCreateOpaqueDataChannelNV = nullptr;
        PFN_xrDestroyOpaqueDataChannelNV m_xrDestroyOpaqueDataChannelNV = nullptr;
        PFN_xrGetOpaqueDataChannelStateNV m_xrGetOpaqueDataChannelStateNV = nullptr;
        PFN_xrReceiveOpaqueDataChannelNV m_xrReceiveOpaqueDataChannelNV = nullptr;
        PFN_xrShutdownOpaqueDataChannelNV m_xrShutdownOpaqueDataChannelNV = nullptr;

        // Only used by the receive thread.
        XrOpaqueDataChannelNV m_channel = XR_NULL_HANDLE;
        XrResult m_lastError = XR_SUCCESS;
        bool m_hasCreatedChannel = false;
        bool m_hasReceivedMessage = false;
        bool m_hasLoggedUnknownMessage = false;

        mutable std::mutex m_inputMutex;
        std::array<HeadsetControllerInput, 2> m_input;
        std::optional<std::chrono::steady_clock::time_point> m_lastMessageTime;

        std::atomic<bool> m_isStopRequested = false;
        std::thread m_thread;
    };
} // namespace

namespace driver {
    std::unique_ptr<IHeadsetInputChannel> CreateHeadsetInputChannel(xr::InstanceHandle& instance, XrSystemId systemId) {
        return std::make_unique<HeadsetInputChannel>(instance, systemId);
    }
} // namespace driver
