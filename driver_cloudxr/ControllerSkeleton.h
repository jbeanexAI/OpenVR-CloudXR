// MIT License
//
// Copyright(c) 2018-2019 polygraphene
// Copyright(c) 2020-2024 alvr-org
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

    // A hand skeleton for motion controllers, inferred from their touch sensors and analog inputs.
    // Ported from ALVR's inferred controller skeleton (alvr/server_openvr/cpp/alvr_server/Controller.cpp).
    class InferredHandSkeleton {
      public:
        static constexpr uint32_t BoneCount = 31;

        struct Inputs {
            bool thumbTouch = false;
            bool triggerTouch = false;
            float triggerValue = 0.f;
            bool gripTouch = false;
            float gripValue = 0.f;
        };

        explicit InferredHandSkeleton(bool isLeft) : m_isLeft(isLeft) {
        }

        // Call once per frame: the touch transitions are animated over a number of frames.
        void Update(const Inputs& inputs);

        void GetBoneTransforms(bool withController, vr::VRBoneTransform_t (&transforms)[BoneCount]) const;

      private:
        const bool m_isLeft;

        bool m_thumbTouch = false;
        bool m_lastThumbTouch = false;
        float m_thumbTouchProgress = 0.f;
        bool m_triggerTouch = false;
        bool m_lastTriggerTouch = false;
        float m_triggerTouchProgress = 0.f;
        float m_triggerValue = 0.f;
        float m_gripTouchCurl = 0.f;
        float m_gripCurl = 0.f;
    };

} // namespace driver
