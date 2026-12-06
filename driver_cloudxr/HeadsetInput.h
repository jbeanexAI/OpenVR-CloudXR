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

#pragma once

namespace driver {

    // Controller input that CloudXR does not stream, which the headset app (AVP Stream) reads from the PlayStation VR2
    // Sense controllers and sends over an XR_NV_opaque_data_channel channel.
    struct HeadsetControllerInput {
        bool isConnected = false;
        bool isGripTouched = false;
        // Create on the left controller, Options on the right controller.
        bool isMenuPressed = false;
        // From 0 (empty) to 1 (full).
        std::optional<float> batteryLevel;
        bool isCharging = false;
    };

    struct IHeadsetInputChannel {
        virtual ~IHeadsetInputChannel() = default;
        // The latest input for the left and right controllers, or nothing when the headset app has not sent any for a
        // second.
        virtual std::optional<std::array<HeadsetControllerInput, 2>> GetInput() const = 0;
    };

    std::unique_ptr<IHeadsetInputChannel> CreateHeadsetInputChannel(xr::InstanceHandle& instance, XrSystemId systemId);

} // namespace driver
