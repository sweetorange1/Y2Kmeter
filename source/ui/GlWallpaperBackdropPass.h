#pragma once

// ==========================================================
// GlWallpaperBackdropPass —— 动态桌面壁纸底景纹理绘制与仪表透明度线性融合
//
//   双阶段零额外 FBO 架构（兼容 24-bit RGB 与 32-bit RGBA WGL 帧缓冲，且完美兼容 MilkDrop Blit）：
//     1) renderOpenGL() 起始阶段（alphaFactor = 1.0f）：
//        将预烘焙好的壁纸底景（原系统桌面壁纸 + 压暗 + CRT/像素复古滤镜，或 Y2K 主题底纹）
//        以不透明全屏/裁剪 UV 四边形写入目标 FBO 0，供后续 GlDirectRenderer 与 JUCE 组件层直接按 SRC_ALPHA 叠加；
//     2) renderOpenGLPostComponentBuffer() 收尾阶段（当 effectiveMeterAlpha < 0.999f 时）：
//        利用线性混合恒等式：
//            Lerp(W, W*(1 - Am) + Rm, alpha) = W*(1 - alpha*Am) + alpha*Rm
//        以 glBlendColor(0,0,0, 1 - alpha) + glBlendFunc(GL_CONSTANT_ALPHA, GL_ONE_MINUS_CONSTANT_ALPHA)
//        再叠绘一次同一张壁纸纹理，零 DST_ALPHA 依赖、零离屏 FBO 即可让全部仪表（含 MilkDrop）
//        按仪表透明度与静音自动淡出丝滑融入原桌面壁纸！
// ==========================================================

#include <JuceHeader.h>
#include <juce_opengl/juce_opengl.h>

#include <cstdint>
#include <memory>
#include <vector>

namespace y2k::ui
{
    class GlWallpaperBackdropPass
    {
    public:
        GlWallpaperBackdropPass() = default;

        void drawBackdrop (juce::OpenGLContext& ctx,
                           const juce::Image& image,
                           uint64_t imageGen,
                           juce::Rectangle<float> uvRect,
                           float blendWeight01,
                           float brightnessGain = 1.0f)
        {
            using namespace juce::gl;

            if (! image.isValid() || blendWeight01 <= 0.001f)
                return;
            if (! ensureInitialised (ctx))
                return;
            if (! syncTextureIfNeeded (image, imageGen))
                return;

            const float w = juce::jlimit (0.0f, 1.0f, blendWeight01);

            glBindFramebuffer (GL_DRAW_FRAMEBUFFER, ctx.getFrameBufferID());
            glDisable (GL_SCISSOR_TEST);
            glDisable (GL_DEPTH_TEST);
            glDisable (GL_CULL_FACE);
            glDisable (GL_FRAMEBUFFER_SRGB);
            glColorMask (GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);

            if (w >= 0.999f)
            {
                glDisable (GL_BLEND);
            }
            else
            {
                glEnable (GL_BLEND);
                glBlendEquationSeparate (GL_FUNC_ADD, GL_FUNC_ADD);
                glBlendColor (0.0f, 0.0f, 0.0f, w);
                glBlendFuncSeparate (GL_CONSTANT_ALPHA, GL_ONE_MINUS_CONSTANT_ALPHA,
                                     GL_ONE, GL_ZERO);
            }

            glActiveTexture (GL_TEXTURE0);
            glBindTexture (GL_TEXTURE_2D, texId_);
            glUseProgram (shader_->getProgramID());
            if (uTexLoc_ >= 0)
                glUniform1i (uTexLoc_, 0);
            if (uGainLoc_ >= 0)
                glUniform1f (uGainLoc_, juce::jlimit (0.5f, 1.6f, brightnessGain));

            glBindVertexArray (vao_);
            if (! vboValid_ || vboUvRect_ != uvRect)
            {
                const float u0 = uvRect.getX();
                const float v0 = uvRect.getY();
                const float u1 = uvRect.getRight();
                const float v1 = uvRect.getBottom();

                // OpenGL 屏幕左下角 (-1,-1) 对应图像底部 v1，左上角 (-1,+1) 对应图像顶部 v0
                const float verts[24] = {
                    -1.0f, -1.0f, u0, v1,
                     1.0f, -1.0f, u1, v1,
                    -1.0f,  1.0f, u0, v0,
                     1.0f, -1.0f, u1, v1,
                     1.0f,  1.0f, u1, v0,
                    -1.0f,  1.0f, u0, v0
                };
                glBindBuffer (GL_ARRAY_BUFFER, vbo_);
                glBufferSubData (GL_ARRAY_BUFFER, 0, sizeof (verts), verts);
                glBindBuffer (GL_ARRAY_BUFFER, 0);
                vboUvRect_ = uvRect;
                vboValid_  = true;
            }
            glDrawArrays (GL_TRIANGLES, 0, 6);

            glBindVertexArray (0);
            glBindTexture (GL_TEXTURE_2D, 0);
            glUseProgram (0);

            if (w < 0.999f)
            {
                glBlendColor (0.0f, 0.0f, 0.0f, 0.0f);
                glBlendFuncSeparate (GL_ONE, GL_ONE_MINUS_SRC_ALPHA,
                                     GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
                glDisable (GL_BLEND);
            }
        }

        void release() noexcept
        {
            using namespace juce::gl;

            if (texId_ != 0)
            {
                glDeleteTextures (1, &texId_);
                texId_ = 0;
            }
            if (vbo_ != 0)
            {
                glDeleteBuffers (1, &vbo_);
                vbo_ = 0;
            }
            if (vao_ != 0)
            {
                glDeleteVertexArrays (1, &vao_);
                vao_ = 0;
            }
            shader_.reset();
            std::vector<uint8_t>().swap (uploadScratch_);
            uploadedGen_ = 0;
            texW_        = 0;
            texH_        = 0;
            vboValid_    = false;
            vboUvRect_   = {};
            initChecked_ = false;
            ready_       = false;
        }

    private:
        bool ensureInitialised (juce::OpenGLContext& ctx)
        {
            using namespace juce::gl;

            if (initChecked_)
                return ready_;
            initChecked_ = true;

            static const char* kVert =
                "attribute vec2 aPos;\n"
                "attribute vec2 aUv;\n"
                "varying vec2 vUv;\n"
                "void main()\n"
                "{\n"
                "  vUv = aUv;\n"
                "  gl_Position = vec4(aPos, 0.0, 1.0);\n"
                "}\n";

            static const char* kFrag =
                "varying vec2 vUv;\n"
                "uniform sampler2D uTex;\n"
                "uniform float uGain;\n"
                "void main()\n"
                "{\n"
                "  vec3 rgb = clamp(texture2D(uTex, clamp(vUv, vec2(0.0), vec2(1.0))).rgb * uGain, vec3(0.0), vec3(1.0));\n"
                "  gl_FragColor = vec4(rgb, 1.0);\n"
                "}\n";

            shader_ = std::make_unique<juce::OpenGLShaderProgram> (ctx);
            const bool linked =
                shader_->addVertexShader (juce::OpenGLHelpers::translateVertexShaderToV3 (kVert))
                && shader_->addFragmentShader (juce::OpenGLHelpers::translateFragmentShaderToV3 (kFrag))
                && shader_->link();

            if (! linked)
            {
                shader_.reset();
                ready_ = false;
                return false;
            }

            const GLint aPosLoc = glGetAttribLocation (shader_->getProgramID(), "aPos");
            const GLint aUvLoc  = glGetAttribLocation (shader_->getProgramID(), "aUv");
            uTexLoc_            = glGetUniformLocation (shader_->getProgramID(), "uTex");
            uGainLoc_           = glGetUniformLocation (shader_->getProgramID(), "uGain");
            if (aPosLoc < 0 || aUvLoc < 0)
            {
                shader_.reset();
                ready_ = false;
                return false;
            }

            GLint prevVao = 0, prevVbo = 0;
            glGetIntegerv (GL_VERTEX_ARRAY_BINDING, &prevVao);
            glGetIntegerv (GL_ARRAY_BUFFER_BINDING, &prevVbo);

            glGenVertexArrays (1, &vao_);
            glGenBuffers (1, &vbo_);
            glBindVertexArray (vao_);
            glBindBuffer (GL_ARRAY_BUFFER, vbo_);
            glBufferData (GL_ARRAY_BUFFER, 24 * sizeof (float), nullptr, GL_STREAM_DRAW);

            glEnableVertexAttribArray ((GLuint) aPosLoc);
            glVertexAttribPointer ((GLuint) aPosLoc, 2, GL_FLOAT, GL_FALSE, 4 * sizeof (float), (const void*) 0);
            glEnableVertexAttribArray ((GLuint) aUvLoc);
            glVertexAttribPointer ((GLuint) aUvLoc,  2, GL_FLOAT, GL_FALSE, 4 * sizeof (float), (const void*) (2 * sizeof (float)));

            glBindVertexArray ((GLuint) prevVao);
            glBindBuffer (GL_ARRAY_BUFFER, (GLuint) prevVbo);

            ready_ = (vao_ != 0 && vbo_ != 0);
            return ready_;
        }

        bool syncTextureIfNeeded (const juce::Image& img, uint64_t gen)
        {
            using namespace juce::gl;

            const int w = img.getWidth();
            const int h = img.getHeight();
            if (w <= 0 || h <= 0)
                return false;

            if (texId_ != 0 && uploadedGen_ == gen && gen != 0 && texW_ == w && texH_ == h)
                return true;

            if (texId_ == 0)
            {
                glGenTextures (1, &texId_);
                if (texId_ == 0)
                    return false;
            }

            // Reuse uploadScratch_ across live slider updates (eliminates 60Hz 33.2 MB VirtualAlloc/VirtualFree churn at 4K;
            // freed cleanly in release() when exiting wallpaper mode).
            const size_t neededBytes = (size_t) w * (size_t) h * 4u;
            if (uploadScratch_.size() != neededBytes)
                uploadScratch_.resize (neededBytes);
            auto& uploadBuf = uploadScratch_;
            {
                juce::Image::BitmapData bd (img, juce::Image::BitmapData::readOnly);
                const int stride = bd.pixelStride;
                if (bd.pixelFormat == juce::Image::RGB)
                {
                    for (int y = 0; y < h; ++y)
                    {
                        const uint8_t* px = bd.getLinePointer (y);
                        uint8_t* dst = uploadBuf.data() + (size_t) y * (size_t) w * 4u;
                        for (int x = 0; x < w; ++x, px += stride)
                        {
                            const auto& p = *reinterpret_cast<const juce::PixelRGB*> (px);
                            dst[x * 4 + 0] = p.getRed();
                            dst[x * 4 + 1] = p.getGreen();
                            dst[x * 4 + 2] = p.getBlue();
                            dst[x * 4 + 3] = 255u;
                        }
                    }
                }
                else if (bd.pixelFormat == juce::Image::ARGB && stride == (int) sizeof (juce::PixelARGB))
                {
                    for (int y = 0; y < h; ++y)
                    {
                        const auto* sRow = reinterpret_cast<const juce::PixelARGB*> (bd.getLinePointer (y));
                        uint8_t* dst = uploadBuf.data() + (size_t) y * (size_t) w * 4u;
                        for (int x = 0; x < w; ++x)
                        {
                            const juce::Colour c (sRow[x]);
                            dst[x * 4 + 0] = c.getRed();
                            dst[x * 4 + 1] = c.getGreen();
                            dst[x * 4 + 2] = c.getBlue();
                            dst[x * 4 + 3] = 255u;
                        }
                    }
                }
                else
                {
                    for (int y = 0; y < h; ++y)
                    {
                        uint8_t* dst = uploadBuf.data() + (size_t) y * (size_t) w * 4u;
                        for (int x = 0; x < w; ++x)
                        {
                            const juce::Colour c = bd.getPixelColour (x, y);
                            dst[x * 4 + 0] = c.getRed();
                            dst[x * 4 + 1] = c.getGreen();
                            dst[x * 4 + 2] = c.getBlue();
                            dst[x * 4 + 3] = 255u;
                        }
                    }
                }
            }

            GLint prevAlign = 4;
            glGetIntegerv (GL_UNPACK_ALIGNMENT, &prevAlign);
           #if ! JUCE_OPENGL_ES
            GLint prevRowLen = 0;
            glGetIntegerv (GL_UNPACK_ROW_LENGTH, &prevRowLen);
            glPixelStorei (GL_UNPACK_ROW_LENGTH, 0);
           #endif

            glActiveTexture (GL_TEXTURE0);
            glBindTexture (GL_TEXTURE_2D, texId_);
            glPixelStorei (GL_UNPACK_ALIGNMENT, 1);

            if (texW_ != w || texH_ != h)
            {
                glTexParameteri (GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
                glTexParameteri (GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
                glTexParameteri (GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
                glTexParameteri (GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
                glTexImage2D (GL_TEXTURE_2D, 0, GL_RGBA8, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, uploadBuf.data());
                texW_ = w;
                texH_ = h;
            }
            else
            {
                glTexSubImage2D (GL_TEXTURE_2D, 0, 0, 0, w, h, GL_RGBA, GL_UNSIGNED_BYTE, uploadBuf.data());
            }

           #if ! JUCE_OPENGL_ES
            glPixelStorei (GL_UNPACK_ROW_LENGTH, prevRowLen);
           #endif
            glPixelStorei (GL_UNPACK_ALIGNMENT, prevAlign);
            glBindTexture (GL_TEXTURE_2D, 0);
            uploadedGen_ = gen;
            return true;
        }

        std::unique_ptr<juce::OpenGLShaderProgram> shader_;
        std::vector<uint8_t>                       uploadScratch_;
        juce::Rectangle<float>                     vboUvRect_    {};
        GLuint   vao_         = 0;
        GLuint   vbo_         = 0;
        GLuint   texId_       = 0;
        GLint    uTexLoc_     = -1;
        GLint    uGainLoc_    = -1;
        int      texW_        = 0;
        int      texH_        = 0;
        uint64_t uploadedGen_ = 0;
        bool     vboValid_    = false;
        bool     initChecked_ = false;
        bool     ready_       = false;
    };
} // namespace y2k::ui
