#pragma once

#include <JuceHeader.h>
#include <juce_opengl/juce_opengl.h>
#include <cmath>
#include <cstring>
#include <memory>
#include <unordered_map>
#include <vector>

#include "source/diag/Y2KDiagLog.h"
#include "source/ui/GlDirectModule.h"
#include "source/ui/GlLiquidLens.h"
#include "source/ui/ModuleGeometry.h"
#include "source/ui/PinkXPStyle.h"
#include "source/ui/SkinCraft.h"
#include "source/Y2KLogging.h"

// ================================================================
// GlDirectRenderer —— 跨宿主可复用的 GL 直渲染统一管线（v3.5）
//
//   由 Y2KmeterAudioProcessorEditor（嵌入态）与 FloatingModuleWindow（脱离态）
//   共同持有，确保所有 8 个 GlDirectModuleBase 模块在停靠与独立浮窗两种模式下
//   走完全一致的 GPU 渲染管线（同一套着色器、2x SSAA、多通道残影 FBO、列主序
//   增量纹理补丁、CRT/Glass/Neon 画布后处理与透明覆层预乘合成）。
//
//   每上下文隔离设计：
//     · 每个 OpenGLContext 拥有独立的 GlDirectRenderer 实例，内部以单调递增的
//       glResourceKey 维护本上下文创建的 VBO / FBO / Texture / TrailFBO；
//     · 模块在 Editor ↔ FloatingModuleWindow 间迁移时，旧宿主仅通过
//       scheduleReleaseModule(key) 在下一次 GL 帧或上下文关闭时回收旧句柄，
//       新宿主懒创建新句柄 —— 彻底杜绝跨 HGLRC 句柄串扰与 UI 线程阻塞。
// ================================================================
class GlDirectRenderer
{
public:
    GlDirectRenderer() = default;
    ~GlDirectRenderer() = default;

    struct FrameGuard
    {
        bool prevSrgb = false;
        bool active   = false;
    };

    static bool isGloballyDisabled() noexcept
    {
        static const bool disabled =
            juce::SystemStats::getEnvironmentVariable ("Y2K_NO_S3D_GL", "").isNotEmpty();
        return disabled;
    }

    bool isReady() const noexcept { return ! isGloballyDisabled() && glReady_; }

    // 必须在目标 OpenGLContext 当前激活的 GL 线程上调用
    bool ensureInitialised (juce::OpenGLContext& ctx)
    {
        using namespace juce::gl;

        if (isGloballyDisabled())
            return false;

        if (initChecked_)
            return glReady_;

        initChecked_ = true;

        const char* vs =
            "attribute vec2 position;\n"
            "attribute vec4 colour;\n"
            "uniform vec4 transform;\n"
            "uniform vec4 ndcScale;\n"
            "uniform float snapMode;\n"
            "varying vec4 vColour;\n"
            "void main()\n"
            "{\n"
            "  vec2 px = position * transform.xy + transform.zw;\n"
            "  if (snapMode > 0.5) px = floor (px) + vec2 (0.5);\n"
            "  gl_Position = vec4 (px * ndcScale.xy + ndcScale.zw, 0.0, 1.0);\n"
            "  vColour = colour;\n"
            "}\n";
        const char* fs =
            "varying vec4 vColour;\n"
            "void main() { gl_FragColor = vColour; }\n";

        shader_ = std::make_unique<juce::OpenGLShaderProgram> (ctx);
        const bool shaderAdded = shader_->addVertexShader (juce::OpenGLHelpers::translateVertexShaderToV3 (vs))
                              && shader_->addFragmentShader (juce::OpenGLHelpers::translateFragmentShaderToV3 (fs));
        if (shaderAdded)
        {
            glBindAttribLocation (shader_->getProgramID(), 0, "position");
            glBindAttribLocation (shader_->getProgramID(), 1, "colour");
        }
        if (shaderAdded && shader_->link())
        {
            shader_->use();
            transformUniform_.reset (new juce::OpenGLShaderProgram::Uniform (*shader_, "transform"));
            ndcUniform_.reset (new juce::OpenGLShaderProgram::Uniform (*shader_, "ndcScale"));
            snapUniform_.reset (new juce::OpenGLShaderProgram::Uniform (*shader_, "snapMode"));
            glUseProgram (shader_->getProgramID());
            posAttrib_ = (int) glGetAttribLocation (shader_->getProgramID(), "position");
            colAttrib_ = (int) glGetAttribLocation (shader_->getProgramID(), "colour");

            glGenVertexArrays (1, &vao_);
            glBindVertexArray (vao_);
            glBindVertexArray (0);
            glBindBuffer (GL_ARRAY_BUFFER, 0);
            glGenBuffers (1, &quadVbo_);

            GLint queriedMaxTex = 4096;
            glGetIntegerv (GL_MAX_TEXTURE_SIZE, &queriedMaxTex);
            maxTexSize_ = juce::jlimit (2048, 8192, (int) queriedMaxTex);

            glReady_ = (posAttrib_ >= 0 && colAttrib_ >= 0);
        }

        Y2K_LOG (glReady_ ? juce::String ("[GlDirect] vertex shader link OK")
                          : juce::String ("[GlDirect] vertex shader link FAILED"));
        Y2K_DIAGC ("GL", juce::String ("s3d vertex shader link ")
                              + (glReady_ ? "OK" : "FAILED（模块将回退软件绘制）"));

        // 纹理通道 + trail FBO 合成着色器
        const char* tvs =
            "attribute vec2 position;\n"
            "attribute vec2 texCoord;\n"
            "uniform vec4 transform;\n"
            "uniform vec4 ndcScale;\n"
            "varying vec2 vUv;\n"
            "void main()\n"
            "{\n"
            "  vec2 px = position * transform.xy + transform.zw;\n"
            "  gl_Position = vec4 (px * ndcScale.xy + ndcScale.zw, 0.0, 1.0);\n"
            "  vUv = texCoord;\n"
            "}\n";
        const char* tfs =
            "varying vec2 vUv;\n"
            "uniform sampler2D tex;\n"
            "uniform vec2 texWindow;\n"
            "void main()\n"
            "{\n"
            "  vec2 uv = vec2 (vUv.x * texWindow.y + texWindow.x, vUv.y);\n"
            "  gl_FragColor = texture2D (tex, uv);\n"
            "}\n";

        texShader_ = std::make_unique<juce::OpenGLShaderProgram> (ctx);
        const bool texAdded = texShader_->addVertexShader (juce::OpenGLHelpers::translateVertexShaderToV3 (tvs))
                           && texShader_->addFragmentShader (juce::OpenGLHelpers::translateFragmentShaderToV3 (tfs));
        if (texAdded)
        {
            glBindAttribLocation (texShader_->getProgramID(), 0, "position");
            glBindAttribLocation (texShader_->getProgramID(), 1, "texCoord");
        }
        if (texAdded && texShader_->link())
        {
            texShader_->use();
            texTransformUniform_.reset (new juce::OpenGLShaderProgram::Uniform (*texShader_, "transform"));
            texNdcUniform_.reset (new juce::OpenGLShaderProgram::Uniform (*texShader_, "ndcScale"));
            texWindowUniform_.reset (new juce::OpenGLShaderProgram::Uniform (*texShader_, "texWindow"));
            glUseProgram (texShader_->getProgramID());
            texPosAttrib_ = (int) glGetAttribLocation (texShader_->getProgramID(), "position");
            texUvAttrib_  = (int) glGetAttribLocation (texShader_->getProgramID(), "texCoord");
            if (texPosAttrib_ < 0 || texUvAttrib_ < 0)
                texShader_.reset();
        }
        else
        {
            texShader_.reset();
        }

        // 轻量画布视觉风格后处理着色器（CRT 扫描线+暗角 / Neon 柔光内沿）
        const char* fxVs =
            "attribute vec2 position;\n"
            "attribute vec2 texCoord;\n"
            "uniform vec4 transform;\n"
            "uniform vec4 ndcScale;\n"
            "varying vec2 vUv;\n"
            "void main()\n"
            "{\n"
            "  vec2 px = position * transform.xy + transform.zw;\n"
            "  gl_Position = vec4 (px * ndcScale.xy + ndcScale.zw, 0.0, 1.0);\n"
            "  vUv = texCoord;\n"
            "}\n";
        const char* fxFs =
            "varying vec2 vUv;\n"
            "uniform vec4 fxParams;\n"
            "uniform vec4 fxTint;\n"
            "uniform vec2 fxRectSize;\n"
            "void main()\n"
            "{\n"
            "  vec3 rgb = vec3 (0.0);\n"
            "  float alpha = 0.0;\n"
            "  if (fxParams.x > 0.001 || fxParams.y > 0.001)\n"
            "  {\n"
            "    float pitch = max (2.0, fxTint.a);\n"
            "    float row = floor (vUv.y * fxRectSize.y);\n"
            "    float scan = (mod (row, pitch) >= 1.0) ? fxParams.x : 0.0;\n"
            "    vec2 d = (vUv - vec2 (0.5)) * 2.0;\n"
            "    float vig = clamp ((dot (d, d) - 0.50) * 0.72, 0.0, 1.0) * fxParams.y;\n"
            "    alpha = clamp (scan + vig, 0.0, 0.38);\n"
            "    rgb = vec3 (0.0);\n"
            "  }\n"
            "  if (fxParams.z > 0.001)\n"
            "  {\n"
            "    float band = clamp (1.0 - vUv.y / 0.40, 0.0, 1.0);\n"
            "    float dx = (vUv.x - 0.5) * 2.0;\n"
            "    float xCurve = 1.0 - 0.18 * dx * dx;\n"
            "    float dome = band * band * xCurve * fxParams.z;\n"
            "    float topEdge = (vUv.y * fxRectSize.y < 1.25) ? (fxParams.z * 0.90) : 0.0;\n"
            "    float sheenA = clamp (dome + topEdge, 0.0, 0.30);\n"
            "    rgb = mix (rgb, vec3 (1.0), sheenA / max (alpha + sheenA, 0.0001));\n"
            "    alpha = clamp (alpha + sheenA * (1.0 - alpha), 0.0, 0.45);\n"
            "  }\n"
            "  if (fxParams.w > 0.001)\n"
            "  {\n"
            "    vec2 px = vUv * fxRectSize;\n"
            "    float edgeDist = min (min (px.x, fxRectSize.x - px.x),\n"
            "                          min (px.y, fxRectSize.y - px.y));\n"
            "    float rim = exp (-max (edgeDist, 0.0) * 0.48) * fxParams.w;\n"
            "    float rimA = clamp (rim, 0.0, 0.28);\n"
            "    rgb = mix (rgb, fxTint.rgb, rimA / max (alpha + rimA, 0.0001));\n"
            "    alpha = clamp (alpha + rimA * (1.0 - alpha), 0.0, 0.45);\n"
            "  }\n"
            "  if (alpha <= 0.001)\n"
            "    discard;\n"
            "  gl_FragColor = vec4 (rgb, alpha);\n"
            "}\n";

        skinFxShader_ = std::make_unique<juce::OpenGLShaderProgram> (ctx);
        const bool fxAdded = skinFxShader_->addVertexShader (juce::OpenGLHelpers::translateVertexShaderToV3 (fxVs))
                          && skinFxShader_->addFragmentShader (juce::OpenGLHelpers::translateFragmentShaderToV3 (fxFs));
        if (fxAdded)
        {
            glBindAttribLocation (skinFxShader_->getProgramID(), 0, "position");
            glBindAttribLocation (skinFxShader_->getProgramID(), 1, "texCoord");
        }
        if (fxAdded && skinFxShader_->link())
        {
            skinFxShader_->use();
            fxTransformUniform_.reset (new juce::OpenGLShaderProgram::Uniform (*skinFxShader_, "transform"));
            fxNdcUniform_.reset (new juce::OpenGLShaderProgram::Uniform (*skinFxShader_, "ndcScale"));
            fxParamsUniform_.reset (new juce::OpenGLShaderProgram::Uniform (*skinFxShader_, "fxParams"));
            fxTintUniform_.reset (new juce::OpenGLShaderProgram::Uniform (*skinFxShader_, "fxTint"));
            fxRectSizeUniform_.reset (new juce::OpenGLShaderProgram::Uniform (*skinFxShader_, "fxRectSize"));
            glUseProgram (skinFxShader_->getProgramID());
            fxPosAttrib_ = (int) glGetAttribLocation (skinFxShader_->getProgramID(), "position");
            fxUvAttrib_  = (int) glGetAttribLocation (skinFxShader_->getProgramID(), "texCoord");
            if (fxPosAttrib_ < 0 || fxUvAttrib_ < 0)
                resetSkinFxShader();
        }
        else
        {
            resetSkinFxShader();
        }

        return glReady_;
    }

    FrameGuard beginFrame (int vw, int vh, unsigned int targetFbo = 0)
    {
        using namespace juce::gl;
        targetFbo_    = targetFbo;
        inFrameBatch_ = true;
        FrameGuard g;
        g.prevSrgb = (glIsEnabled (GL_FRAMEBUFFER_SRGB) != GL_FALSE);
        g.active   = true;

        flushPendingReleases();

        glBindFramebuffer (GL_FRAMEBUFFER, targetFbo_);
        glViewport (0, 0, vw, vh);
        glDisable (GL_CULL_FACE);
        glDisable (GL_SCISSOR_TEST);
        glDisable (GL_STENCIL_TEST);
        glDisable (GL_DEPTH_TEST);
        glDisable (GL_RASTERIZER_DISCARD);
        glDisable (GL_FRAMEBUFFER_SRGB);
        glColorMask (GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
        glDepthMask (GL_FALSE);
        glBlendEquation (GL_FUNC_ADD);
        glEnable (GL_BLEND);
        glBlendFuncSeparate (GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
        glActiveTexture (GL_TEXTURE0);
        glBindBuffer (GL_PIXEL_UNPACK_BUFFER, 0);

        if (isReady())
        {
            shader_->use();
            ndcUniform_->set (2.0f / (float) vw, 2.0f / (float) vh, -1.0f, -1.0f);
            glBindVertexArray (vao_);
        }
        return g;
    }

    void endFrame (const FrameGuard& g)
    {
        using namespace juce::gl;
        inFrameBatch_ = false;
        if (! g.active)
            return;

        if (isReady())
        {
            glDisable (GL_SCISSOR_TEST);
            glBindVertexArray (0);
            glBindBuffer (GL_ARRAY_BUFFER, 0);
            glUseProgram (0);
            glEnable (GL_BLEND);
            glBlendFunc (GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
        }

        if (g.prevSrgb)
            glEnable (GL_FRAMEBUFFER_SRGB);
        else
            glDisable (GL_FRAMEBUFFER_SRGB);
    }

    void renderModule (juce::Component& hostComponent,
                       GlDirectModuleBase& mod,
                       float dpiScale,
                       int /*hostLogicalH*/,
                       int hostPhysH,
                       int vw,
                       int vh,
                       juce::Rectangle<int> hostClipPx = {})
    {
        using namespace juce::gl;
        if (! isReady())
            return;

        // Keep GPU clears and readouts inside the plot. Rounded and cut-out
        // shells must leave the underlying sibling or desktop intact.
        const auto outerClip = hostClipPx;
        const bool glassFrame = PinkXP::Liquid::enabled() && ! mod.isPanelChromeHidden();
        if (! mod.isPanelChromeHidden() && PinkXP::ModuleGeometry::needsUnderlay())
        {
            const auto plot = hostComponent.getLocalArea (&mod, mod.getContentBounds());
            const auto pixels = GlLiquidLens::toPixels (plot, dpiScale, hostPhysH);
            hostClipPx = outerClip.isEmpty() ? pixels : pixels.getIntersection (outerClip);
            if (hostClipPx.isEmpty()) return;
        }
        auto snap = mod.getGlSnapshot();
        if (snap == nullptr)
        {
            mod.diagSetVisible (true);
            return;
        }

        // A resize can precede the next analyser frame. Restrict the stale
        // texture and its overlay to this module, preserving any tighter clip.
        if (! snap->texTargetRect.isEmpty() && ! mod.getLocalBounds().contains (snap->texTargetRect))
        {
            const auto area = hostComponent.getLocalArea (&mod, mod.getLocalBounds());
            const auto pixels = GlLiquidLens::toPixels (area, dpiScale, hostPhysH);
            hostClipPx = hostClipPx.isEmpty() ? pixels : pixels.getIntersection (hostClipPx);
            if (hostClipPx.isEmpty()) return;
        }
        const bool hasHostClip = ! hostClipPx.isEmpty();
        auto applyHostScissor = [&] ()
        {
            if (hasHostClip)
            {
                glEnable (GL_SCISSOR_TEST);
                glScissor (hostClipPx.getX(), hostClipPx.getY(),
                           hostClipPx.getWidth(), hostClipPx.getHeight());
            }
            else
            {
                glDisable (GL_SCISSOR_TEST);
            }
        };

        const bool dOn = y2k::diag::isEnabled();
        const double dStart = dOn ? juce::Time::getMillisecondCounterHiRes() : 0.0;
        const auto& skinTokens = PinkXP::getSkinTokens();
        const bool isTransparentBackdrop = PinkXP::isTransparentBackdrop() || PinkXP::isWallpaperCleanOverlay();
        constexpr GLenum fboFilter = GL_LINEAR;

        auto diagCheckGl = [dOn] (const char* where)
        {
            if (! dOn) return;
            const GLenum e = juce::gl::glGetError();
            if (e != juce::gl::GL_NO_ERROR)
                Y2K_DIAG ("GL", juce::String ("module GL error @ ") + where
                                      + " = 0x" + juce::String::toHexString ((int) e));
        };

        auto& gpu = moduleStates_[mod.glResourceKey];

        if ((snap->segments.empty() || snap->vertices.empty()) && snap->texW <= 0 && ! snap->trailFbo)
        {
            if (isTransparentBackdrop)
            {
                gpu.lastUploadedVersion = snap->version;
                if (! mod.glDirectActive.load (std::memory_order_acquire))
                {
                    mod.glDirectActive.store (true, std::memory_order_release);
                    mod.forceRepaintImmediate();
                }
            }
            mod.diagSetVisible (true);
            return;
        }

        // 状态重置：beginFrame 批处理内只需复位模块间可变绑定，独立调用时完整重置 2D 基线
        glBindFramebuffer (GL_FRAMEBUFFER, targetFbo_);
        glViewport (0, 0, vw, vh);
        glDisable (GL_SCISSOR_TEST);
        if (! inFrameBatch_)
        {
            glDisable (GL_CULL_FACE);
            glDisable (GL_STENCIL_TEST);
            glDisable (GL_DEPTH_TEST);
            glDisable (GL_RASTERIZER_DISCARD);
            glDisable (GL_FRAMEBUFFER_SRGB);
            glColorMask (GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
            glDepthMask (GL_FALSE);
            glBlendEquation (GL_FUNC_ADD);
            glEnable (GL_BLEND);
            glBlendFuncSeparate (GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
            glActiveTexture (GL_TEXTURE0);
            glBindBuffer (GL_PIXEL_UNPACK_BUFFER, 0);
        }
        glBindVertexArray (vao_);

        // 先清底色，防止 FBO/blit 异常或跨上下文首帧未清底产生上一帧拖影（透明模式跳过）
        if (! isTransparentBackdrop)
        {
            // Use the same physical origin and rounded edges as the other
            // passes. Flipping in logical pixels first can erase a neighbour's
            // last row at fractional desktop scaling.
            auto clearRect = GlLiquidLens::toPixels (hostComponent.getLocalArea (&mod, mod.getLocalBounds()),
                                                     dpiScale, hostPhysH);
            if (hasHostClip)
                clearRect = clearRect.getIntersection (hostClipPx);

            if (! clearRect.isEmpty())
            {
                const auto c = PinkXP::isGreenScreenBackdrop()
                                   ? PinkXP::chromaKeyGreen()
                                   : PinkXP::Craft::panelSurfaceColour();
                glEnable (GL_SCISSOR_TEST);
                glScissor (clearRect.getX(), clearRect.getY(),
                           clearRect.getWidth(), clearRect.getHeight());
                glClearColor (c.getFloatRed(), c.getFloatGreen(), c.getFloatBlue(), 1.0f);
                glClear (GL_COLOR_BUFFER_BIT);
                glDisable (GL_SCISSOR_TEST);
            }
        }
        diagCheckGl ("state-reset");

        if (dOn)
            y2k::diag::setPhase (mod.diagRenderPhase.c_str());

        struct DiagRenderScope
        {
            GlDirectModuleBase& m;
            double startMs;
            bool   on;
            ~DiagRenderScope()
            {
                if (on)
                    m.diagOnRendered (juce::Time::getMillisecondCounterHiRes() - startMs);
            }
        } diagRenderScope { mod, dStart, dOn };
        juce::ignoreUnused (diagRenderScope);

        const bool needUpload = (snap->version != gpu.lastUploadedVersion);
        if (gpu.glVbo == 0)
            glGenBuffers (1, &gpu.glVbo);

        auto setVertexAttribs = [&] ()
        {
            glBindBuffer (GL_ARRAY_BUFFER, gpu.glVbo);
            glVertexAttribPointer ((GLuint) posAttrib_, 2, GL_FLOAT, GL_FALSE, 24, nullptr);
            glEnableVertexAttribArray ((GLuint) posAttrib_);
            glVertexAttribPointer ((GLuint) colAttrib_, 4, GL_FLOAT, GL_FALSE, 24, (void*) 8);
            glEnableVertexAttribArray ((GLuint) colAttrib_);
        };

        auto disableVertexAttribs = [&] ()
        {
            if (posAttrib_ >= 0) glDisableVertexAttribArray ((GLuint) posAttrib_);
            if (colAttrib_ >= 0) glDisableVertexAttribArray ((GLuint) colAttrib_);
        };

        auto drawTexQuad = [&] (GLuint tex, juce::Rectangle<int> target,
                                float scrollU, float winW, bool transposed = false, bool swapXY = false)
        {
            const auto tl = hostComponent.getLocalPoint (&mod, juce::Point<int>());
            glActiveTexture (GL_TEXTURE0);
            glBindTexture (GL_TEXTURE_2D, tex);
            texShader_->use();
            texNdcUniform_->set (2.0f / (float) vw, 2.0f / (float) vh, -1.0f, -1.0f);
            texTransformUniform_->set (dpiScale, -dpiScale,
                                       (float) tl.x * dpiScale,
                                       (float) hostPhysH - (float) tl.y * dpiScale);
            const float x0 = (float) target.getX(), y0 = (float) target.getY();
            const float x1 = (float) target.getRight(), y1 = (float) target.getBottom();
            float quad[24];
            if (transposed)
            {
                texWindowUniform_->set (0.0f, 1.0f);
                const float vL = scrollU;
                const float vR = scrollU + winW;
                const float uTR = swapXY ? 1.0f : 0.0f, vTR = swapXY ? vL : vR;
                const float uBL = swapXY ? 0.0f : 1.0f, vBL = swapXY ? vR : vL;
                const float q[24] = {
                    x0, y0, 0.0f, vL,  x1, y0, uTR, vTR,  x0, y1, uBL, vBL,
                    x1, y0, uTR, vTR,  x1, y1, 1.0f, vR,  x0, y1, uBL, vBL,
                };
                std::memcpy (quad, q, sizeof (quad));
            }
            else
            {
                texWindowUniform_->set (scrollU, winW);
                const float q[24] = {
                    x0, y0, 0.0f, 1.0f,  x1, y0, 1.0f, 1.0f,  x0, y1, 0.0f, 0.0f,
                    x1, y0, 1.0f, 1.0f,  x1, y1, 1.0f, 0.0f,  x0, y1, 0.0f, 0.0f,
                };
                std::memcpy (quad, q, sizeof (quad));
            }
            const size_t qOff = streamQuadBytes (quad, sizeof (quad));
            glVertexAttribPointer ((GLuint) texPosAttrib_, 2, GL_FLOAT, GL_FALSE, 16, (const void*) (uintptr_t) qOff);
            glEnableVertexAttribArray ((GLuint) texPosAttrib_);
            glVertexAttribPointer ((GLuint) texUvAttrib_, 2, GL_FLOAT, GL_FALSE, 16, (const void*) (uintptr_t) (qOff + 8u));
            glEnableVertexAttribArray ((GLuint) texUvAttrib_);
            glDrawArrays (GL_TRIANGLES, 0, 6);
            glDisableVertexAttribArray ((GLuint) texPosAttrib_);
            glDisableVertexAttribArray ((GLuint) texUvAttrib_);
        };

        auto drawSkinFxQuad = [&] (juce::Rectangle<int> target)
        {
            if (skinFxShader_ == nullptr)
                return;

            const auto tl = hostComponent.getLocalPoint (&mod, juce::Point<int>());
            glBindFramebuffer (GL_FRAMEBUFFER, targetFbo_);
            glViewport (0, 0, vw, vh);
            glEnable (GL_BLEND);
            glBlendEquation (GL_FUNC_ADD);
            glBlendFuncSeparate (GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ONE, GL_ONE_MINUS_SRC_ALPHA);

            skinFxShader_->use();
            fxNdcUniform_->set (2.0f / (float) vw, 2.0f / (float) vh, -1.0f, -1.0f);
            fxTransformUniform_->set (dpiScale, -dpiScale,
                                      (float) tl.x * dpiScale,
                                      (float) hostPhysH - (float) tl.y * dpiScale);

            const float scanAlpha  = (skinTokens.frameStyle == PinkXP::FrameStyle::crtPhosphor)
                                         ? juce::jlimit (0.0f, 0.10f, skinTokens.scanlineAlpha)
                                         : 0.0f;
            const float vigAlpha   = (skinTokens.frameStyle == PinkXP::FrameStyle::crtPhosphor)
                                         ? juce::jlimit (0.0f, 0.28f, skinTokens.vignetteAlpha)
                                         : 0.0f;
            const float sheenAlpha = (skinTokens.frameStyle == PinkXP::FrameStyle::frostedGlass)
                                         ? juce::jlimit (0.0f, 0.14f, skinTokens.surfaceSheenAlpha)
                                         : 0.0f;
            const float rimAlpha   = (skinTokens.frameStyle == PinkXP::FrameStyle::neonTube)
                                         ? juce::jlimit (0.0f, 0.24f, 0.21f * juce::jlimit (0.6f, 1.15f, skinTokens.glowIntensity))
                                         : 0.0f;
            fxParamsUniform_->set (scanAlpha, vigAlpha, sheenAlpha, rimAlpha);
            fxTintUniform_->set (PinkXP::sel.getFloatRed(),
                                 PinkXP::sel.getFloatGreen(),
                                 PinkXP::sel.getFloatBlue(),
                                 (float) juce::jmax (2, skinTokens.scanlinePitch));
            fxRectSizeUniform_->set ((float) target.getWidth(), (float) target.getHeight());

            const float x0 = (float) target.getX(), y0 = (float) target.getY();
            const float x1 = (float) target.getRight(), y1 = (float) target.getBottom();
            const float quad[24] = {
                x0, y0, 0.0f, 0.0f,  x1, y0, 1.0f, 0.0f,  x0, y1, 0.0f, 1.0f,
                x1, y0, 1.0f, 0.0f,  x1, y1, 1.0f, 1.0f,  x0, y1, 0.0f, 1.0f,
            };
            const size_t qOff = streamQuadBytes (quad, sizeof (quad));
            glVertexAttribPointer ((GLuint) fxPosAttrib_, 2, GL_FLOAT, GL_FALSE, 16, (const void*) (uintptr_t) qOff);
            glEnableVertexAttribArray ((GLuint) fxPosAttrib_);
            glVertexAttribPointer ((GLuint) fxUvAttrib_, 2, GL_FLOAT, GL_FALSE, 16, (const void*) (uintptr_t) (qOff + 8u));
            glEnableVertexAttribArray ((GLuint) fxUvAttrib_);
            glDrawArrays (GL_TRIANGLES, 0, 6);
            glDisableVertexAttribArray ((GLuint) fxPosAttrib_);
            glDisableVertexAttribArray ((GLuint) fxUvAttrib_);
        };

        if (snap->renderToLogical && snap->logicalW > 0 && snap->logicalH > 0)
        {
            shader_->use();

            // Large canvases (> 750x500 = 375k logical px) skip 2x SSAA, but on 125%/150%/200%
            // HiDPI displays we still scale the offscreen FBO to at least native physical DPI
            // (clamped to <= 4096 / GL_MAX_TEXTURE_SIZE) so 4K fullscreen stays 1:1 razor-sharp
            // while 100% DPI (dpiScale == 1.0f) remains bit-for-bit identical.
            const bool  needSsaa    = ((juce::int64) snap->logicalW * (juce::int64) snap->logicalH
                                       <= 750 * 500);
            const float safeDpi     = (dpiScale > 0.0f && std::isfinite (dpiScale)) ? dpiScale : 1.0f;
            const float targetScale = needSsaa ? juce::jmax (2.0f, safeDpi) : juce::jmax (1.0f, safeDpi);
            const int   maxFboDim   = juce::jmin (4096, maxTexSize_);
            const int   fboW        = juce::jlimit (1, maxFboDim,
                                                    juce::roundToInt ((float) snap->logicalW * targetScale));
            const int   fboH        = juce::jlimit (1, maxFboDim,
                                                    juce::roundToInt ((float) snap->logicalH * targetScale));
            const float fboScaleX   = (float) fboW / (float) snap->logicalW;
            const float fboScaleY   = (float) fboH / (float) snap->logicalH;

            const bool rebuildFbo = gpu.glFbo == 0 || gpu.glFboW != fboW || gpu.glFboH != fboH;
            if (rebuildFbo)
            {
                if (gpu.glFbo != 0)
                {
                    glDeleteFramebuffers (1, &gpu.glFbo);
                    glDeleteTextures (1, &gpu.glFboTex);
                    gpu.glFbo = 0;
                    gpu.glFboTex = 0;
                }
                glGenFramebuffers (1, &gpu.glFbo);
                glGenTextures (1, &gpu.glFboTex);
                glBindTexture (GL_TEXTURE_2D, gpu.glFboTex);
                glTexImage2D (GL_TEXTURE_2D, 0, GL_RGBA8, fboW, fboH, 0,
                              GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
                glTexParameteri (GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, (GLint) fboFilter);
                glTexParameteri (GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, (GLint) fboFilter);
                glTexParameteri (GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
                glTexParameteri (GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
                glBindTexture (GL_TEXTURE_2D, 0);
                glBindFramebuffer (GL_FRAMEBUFFER, gpu.glFbo);
                glFramebufferTexture2D (GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0,
                                        GL_TEXTURE_2D, gpu.glFboTex, 0);
                if (dOn)
                {
                    const GLenum st = glCheckFramebufferStatus (GL_FRAMEBUFFER);
                    if (st != GL_FRAMEBUFFER_COMPLETE)
                        Y2K_DIAG ("GL", "module FBO incomplete: status=0x" + juce::String::toHexString ((int) st)
                                              + " size=" + juce::String (fboW) + "x" + juce::String (fboH));
                }
                glBindFramebuffer (GL_FRAMEBUFFER, targetFbo_);
                gpu.glFboW = fboW;
                gpu.glFboH = fboH;
            }

            // The offscreen shader only uses local snapshot geometry and the
            // physical size above. Reuse those pixels on compositor wakeups.
            // Host position, clipping, skin effects and blending still run below.
            if (needUpload || rebuildFbo || gpu.glFboTransparent != isTransparentBackdrop)
            {
                gpu.glFboTransparent = isTransparentBackdrop;
                Y2K_DIAG_PHASE ("gl:draw module (logical FBO)");
                glDisable (GL_SCISSOR_TEST);
                glBindFramebuffer (GL_FRAMEBUFFER, gpu.glFbo);
                glViewport (0, 0, fboW, fboH);
                if (isTransparentBackdrop)
                {
                    glClearColor (0.0f, 0.0f, 0.0f, 0.0f);
                    glClear (GL_COLOR_BUFFER_BIT);
                }
                glBlendFuncSeparate (GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
                ndcUniform_->set (2.0f / (float) fboW, 2.0f / (float) fboH, -1.0f, -1.0f);
                transformUniform_->set (fboScaleX, -fboScaleY,
                                        -(float) snap->canvasLocal.getX() * fboScaleX,
                                        (float) fboH + (float) snap->canvasLocal.getY() * fboScaleY);
                snapUniform_->set (0.0f);

                if (needUpload && ! snap->vertices.empty())
                {
                    glBindBuffer (GL_ARRAY_BUFFER, gpu.glVbo);
                    uploadModuleVbo (gpu, snap->vertices);
                }
                if (! snap->vertices.empty() && gpu.glVboCapBytes > 0)
                {
                    setVertexAttribs();
                    const int availVerts = (int) (snap->vertices.size() / 6u);
                    for (const auto& seg : snap->segments)
                        if (seg.count > 0 && seg.offset >= 0 && seg.offset + seg.count <= availVerts)
                            glDrawArrays (seg.primitive == GlDirectModuleBase::Primitive::Lines ? GL_LINES : GL_TRIANGLES,
                                          seg.offset, seg.count);
                    disableVertexAttribs();
                }
                diagCheckGl ("logical-draw");
            }

            const auto cPos = hostComponent.getLocalPoint (&mod, snap->canvasLocal.getPosition());
            const auto cBR  = hostComponent.getLocalPoint (&mod, snap->canvasLocal.getBottomRight());

            if (isTransparentBackdrop && texShader_ != nullptr)
            {
                glBindFramebuffer (GL_FRAMEBUFFER, targetFbo_);
                glViewport (0, 0, vw, vh);
                applyHostScissor();
                glEnable (GL_BLEND);
                glBlendFunc (GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
                drawTexQuad (gpu.glFboTex, snap->canvasLocal, 0.0f, 1.0f);
                glDisable (GL_SCISSOR_TEST);
                glBlendFuncSeparate (GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
                shader_->use();
            }
            else
            {
                if (! blitBroken_)
                {
                    const bool probeNow = ! blitProbed_;
                    if (probeNow)
                    {
                        blitProbed_ = true;
                        while (juce::gl::glGetError() != juce::gl::GL_NO_ERROR) {}
                    }

                    Y2K_DIAG_PHASE ("gl:BlitFramebuffer (module logical->screen)");
                    glBindFramebuffer (GL_READ_FRAMEBUFFER, gpu.glFbo);
                    glBindFramebuffer (GL_DRAW_FRAMEBUFFER, targetFbo_);
                    glViewport (0, 0, vw, vh);
                    applyHostScissor();
                    glBlitFramebuffer (0, 0, fboW, fboH,
                                       (int) (cPos.x * dpiScale),
                                       (int) (hostPhysH - cBR.y * dpiScale),
                                       (int) (cBR.x * dpiScale),
                                       (int) (hostPhysH - cPos.y * dpiScale),
                                       GL_COLOR_BUFFER_BIT, fboFilter);
                    glDisable (GL_SCISSOR_TEST);
                    glBindFramebuffer (GL_READ_FRAMEBUFFER, 0);

                    if (probeNow)
                    {
                        const GLenum e = juce::gl::glGetError();
                        if (e != juce::gl::GL_NO_ERROR)
                        {
                            blitBroken_ = true;
                            Y2K_DIAGC ("GL", juce::String ("!! glBlitFramebuffer 失败 (0x")
                                                  + juce::String::toHexString ((int) e)
                                                  + ") → 直渲染模块改用纹理 quad 合成回退");
                        }
                    }
                }

                if (blitBroken_ && texShader_ != nullptr)
                {
                    glBindFramebuffer (GL_FRAMEBUFFER, targetFbo_);
                    glViewport (0, 0, vw, vh);
                    applyHostScissor();
                    glBlendFunc (GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
                    drawTexQuad (gpu.glFboTex, snap->canvasLocal, 0.0f, 1.0f);
                    glDisable (GL_SCISSOR_TEST);
                    glBlendFuncSeparate (GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
                    shader_->use();
                }
            }
            diagCheckGl ("logical-fbo-blit");
        }
        else if (snap->trailFbo && snap->texW > 0 && snap->texH > 0 && texShader_ != nullptr)
        {
            const int layerCount = juce::jlimit (1, 3, snap->trailLayers);

            if (gpu.glTrailW != snap->texW || gpu.glTrailH != snap->texH)
            {
                for (int li = 0; li < 3; ++li)
                {
                    if (gpu.glTrailFbo[li] != 0)
                    {
                        glDeleteFramebuffers (1, &gpu.glTrailFbo[li]);
                        glDeleteTextures (1, &gpu.glTrailTex[li]);
                        gpu.glTrailFbo[li] = 0;
                        gpu.glTrailTex[li] = 0;
                    }
                    gpu.glTrailCleared[li] = true;
                }
                gpu.glTrailW = snap->texW;
                gpu.glTrailH = snap->texH;
            }

            for (int li = 0; li < layerCount; ++li)
            {
                if (gpu.glTrailFbo[li] != 0)
                    continue;

                glGenFramebuffers (1, &gpu.glTrailFbo[li]);
                glGenTextures (1, &gpu.glTrailTex[li]);
                glBindTexture (GL_TEXTURE_2D, gpu.glTrailTex[li]);
                glTexImage2D (GL_TEXTURE_2D, 0, GL_RGBA8,
                              snap->texW, snap->texH, 0,
                              GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
                glTexParameteri (GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, (GLint) fboFilter);
                glTexParameteri (GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, (GLint) fboFilter);
                glTexParameteri (GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
                glTexParameteri (GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
                glBindTexture (GL_TEXTURE_2D, 0);
                glBindFramebuffer (GL_FRAMEBUFFER, gpu.glTrailFbo[li]);
                glFramebufferTexture2D (GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0,
                                        GL_TEXTURE_2D, gpu.glTrailTex[li], 0);
                glBindFramebuffer (GL_FRAMEBUFFER, targetFbo_);
                gpu.glTrailCleared[li] = false;
            }

            Y2K_DIAG_PHASE ("gl:draw module (trail FBO)");

            if (needUpload && ! snap->vertices.empty())
            {
                glBindBuffer (GL_ARRAY_BUFFER, gpu.glVbo);
                uploadModuleVbo (gpu, snap->vertices);
            }
            const int availTrailVerts = (int) (snap->vertices.size() / 6u);

            const bool forceClearTrail = mod.glForceTrailClear.exchange (false, std::memory_order_acq_rel);
            glDisable (GL_SCISSOR_TEST);
            for (int li = 0; li < layerCount; ++li)
            {
                // Repainting a cached snapshot (hover, resize, compositor wake)
                // must not age the trail or blend the same samples twice.
                const bool needsClear = ! gpu.glTrailCleared[li] || forceClearTrail
                                     || snap->trailResetVersion > gpu.lastUploadedVersion
                                     || (needUpload && snap->trailClear);
                if ((! needUpload || snap->trailFreeze) && ! needsClear)
                    continue;   // 完全静止：保留现有残影纹理，不做衰减 / -2/255 清残 / 叠点

                glBindFramebuffer (GL_FRAMEBUFFER, gpu.glTrailFbo[li]);
                glViewport (0, 0, snap->texW, snap->texH);
                if (needsClear)
                {
                    glClearColor (0.0f, 0.0f, 0.0f, 0.0f);
                    glClear (GL_COLOR_BUFFER_BIT);
                    gpu.glTrailCleared[li] = true;
                }

                shader_->use();
                ndcUniform_->set (2.0f / (float) snap->texW, 2.0f / (float) snap->texH, -1.0f, -1.0f);
                transformUniform_->set (1.0f, -1.0f, 0.0f, (float) snap->texH);
                snapUniform_->set (0.0f);
                if (! snap->trailFreeze)
                {
                    glBlendFunc (GL_ZERO, GL_ONE_MINUS_SRC_ALPHA);
                    {
                        const float w = (float) snap->texW, h = (float) snap->texH;
                        const float a = 1.0f - snap->trailDecay;
                        const float quad[36] = {
                            0.0f, 0.0f, 1, 1, 1, a,   w, 0.0f, 1, 1, 1, a,   0.0f, h, 1, 1, 1, a,
                            w, 0.0f, 1, 1, 1, a,      w, h, 1, 1, 1, a,      0.0f, h, 1, 1, 1, a,
                        };
                        const size_t qOff = streamQuadBytes (quad, sizeof (quad));
                        glVertexAttribPointer ((GLuint) posAttrib_, 2, GL_FLOAT, GL_FALSE, 24, (const void*) (uintptr_t) qOff);
                        glEnableVertexAttribArray ((GLuint) posAttrib_);
                        glVertexAttribPointer ((GLuint) colAttrib_, 4, GL_FLOAT, GL_FALSE, 24, (const void*) (uintptr_t) (qOff + 8u));
                        glEnableVertexAttribArray ((GLuint) colAttrib_);
                        glDrawArrays (GL_TRIANGLES, 0, 6);
                    }

                    // 残值清零 pass（dst -= 2/255，杜绝 8bit 量化灰点）
                    {
                        constexpr float kFlush = 2.0f / 255.0f;
                        const float w = (float) snap->texW, h = (float) snap->texH;
                        const float quad[36] = {
                            0.0f, 0.0f, kFlush, kFlush, kFlush, kFlush,
                            w, 0.0f, kFlush, kFlush, kFlush, kFlush,
                            0.0f, h, kFlush, kFlush, kFlush, kFlush,
                            w, 0.0f, kFlush, kFlush, kFlush, kFlush,
                            w, h, kFlush, kFlush, kFlush, kFlush,
                            0.0f, h, kFlush, kFlush, kFlush, kFlush,
                        };
                        glBlendEquation (GL_FUNC_REVERSE_SUBTRACT);
                        glBlendFunc (GL_ONE, GL_ONE);
                        const size_t qOff = streamQuadBytes (quad, sizeof (quad));
                        glVertexAttribPointer ((GLuint) posAttrib_, 2, GL_FLOAT, GL_FALSE, 24, (const void*) (uintptr_t) qOff);
                        glVertexAttribPointer ((GLuint) colAttrib_, 4, GL_FLOAT, GL_FALSE, 24, (const void*) (uintptr_t) (qOff + 8u));
                        glDrawArrays (GL_TRIANGLES, 0, 6);
                        glBlendEquation (GL_FUNC_ADD);
                    }
                    disableVertexAttribs();
                }

                glBlendFuncSeparate (GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
                transformUniform_->set (1.0f, -1.0f,
                                        -(float) snap->canvasLocal.getX(),
                                        (float) (snap->texH + snap->canvasLocal.getY()));
                if (! snap->vertices.empty() && gpu.glVboCapBytes > 0)
                {
                    setVertexAttribs();
                    for (size_t si = (size_t) snap->trailSegStart; si < snap->segments.size(); ++si)
                    {
                        const auto& seg = snap->segments[si];
                        if (seg.count <= 0 || seg.offset < 0 || seg.offset + seg.count > availTrailVerts
                            || juce::jlimit (0, layerCount - 1, seg.trailLayer) != li)
                            continue;
                        glDrawArrays (seg.primitive == GlDirectModuleBase::Primitive::Lines ? GL_LINES : GL_TRIANGLES,
                                      seg.offset, seg.count);
                    }
                    disableVertexAttribs();
                }
            }

            glBindFramebuffer (GL_FRAMEBUFFER, targetFbo_);
            glViewport (0, 0, vw, vh);
            applyHostScissor();
            if (! snap->vertices.empty() && gpu.glVboCapBytes > 0)
            {
                const auto tl = hostComponent.getLocalPoint (&mod, juce::Point<int>());
                ndcUniform_->set (2.0f / (float) vw, 2.0f / (float) vh, -1.0f, -1.0f);
                transformUniform_->set (dpiScale, -dpiScale,
                                        (float) tl.x * dpiScale,
                                        (float) hostPhysH - (float) tl.y * dpiScale);
                snapUniform_->set (snap->snapToPixels ? 1.0f : 0.0f);
                setVertexAttribs();
                for (size_t si = 0; si < (size_t) snap->trailSegStart && si < snap->segments.size(); ++si)
                {
                    const auto& seg = snap->segments[si];
                    if (seg.count > 0 && seg.offset >= 0 && seg.offset + seg.count <= availTrailVerts)
                        glDrawArrays (seg.primitive == GlDirectModuleBase::Primitive::Lines ? GL_LINES : GL_TRIANGLES,
                                      seg.offset, seg.count);
                }
                disableVertexAttribs();
            }

            glBlendFunc (GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
            for (int li = 0; li < layerCount; ++li)
                drawTexQuad (gpu.glTrailTex[li], snap->texTargetRect, 0.0f, 1.0f);
            glDisable (GL_SCISSOR_TEST);
            glBlendFuncSeparate (GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
            diagCheckGl ("trail-compose");
        }
        else
        {
            const auto tl = hostComponent.getLocalPoint (&mod, juce::Point<int>());
            Y2K_DIAG_PHASE ("gl:draw module (direct)");
            applyHostScissor();
            shader_->use();
            ndcUniform_->set (2.0f / (float) vw, 2.0f / (float) vh, -1.0f, -1.0f);
            transformUniform_->set (dpiScale, -dpiScale,
                                    (float) tl.x * dpiScale,
                                    (float) hostPhysH - (float) tl.y * dpiScale);
            snapUniform_->set (snap->snapToPixels ? 1.0f : 0.0f);

            if (needUpload && ! snap->vertices.empty())
            {
                glBindBuffer (GL_ARRAY_BUFFER, gpu.glVbo);
                uploadModuleVbo (gpu, snap->vertices);
            }
            if (! snap->vertices.empty() && gpu.glVboCapBytes > 0)
            {
                setVertexAttribs();
                const int availVerts = (int) (snap->vertices.size() / 6u);
                for (const auto& seg : snap->segments)
                    if (seg.count > 0 && seg.offset >= 0 && seg.offset + seg.count <= availVerts)
                        glDrawArrays (seg.primitive == GlDirectModuleBase::Primitive::Lines ? GL_LINES : GL_TRIANGLES,
                                      seg.offset, seg.count);
                disableVertexAttribs();
            }

            if (snap->texW > 0 && snap->texH > 0 && texShader_ != nullptr)
            {
                // texDirty and row patches describe immutable *snapshot* data. A
                // compositor wakeup may draw the same snapshot many times. The
                // texture belongs to this module in this context, so a new or
                // resized texture still needs a full upload even on a redraw.
                const bool needFullUpload = (needUpload && snap->texDirty)
                                         || gpu.glTex == 0
                                         || gpu.glTexW != snap->texW
                                         || gpu.glTexH != snap->texH;
                const size_t requiredPixels = (size_t) snap->texW * (size_t) snap->texH;
                const GLint texFilter = snap->texLinear ? GL_LINEAR : GL_NEAREST;
                const GLint wrapT     = snap->texWrapRepeatT ? GL_REPEAT : GL_CLAMP_TO_EDGE;

                struct ScopedUnpackReset
                {
                    // 避免每次纹理上传执行同步 glGetIntegerv 驱动回读；
                    // 直接设为并恢复 OpenGL 标准默认值（align=4, rowLen=0）。
                    ScopedUnpackReset() noexcept
                    {
                        glPixelStorei (GL_UNPACK_ALIGNMENT, 4);
                       #if ! JUCE_OPENGL_ES
                        glPixelStorei (GL_UNPACK_ROW_LENGTH, 0);
                       #endif
                    }
                    ~ScopedUnpackReset() noexcept
                    {
                        glPixelStorei (GL_UNPACK_ALIGNMENT, 4);
                       #if ! JUCE_OPENGL_ES
                        glPixelStorei (GL_UNPACK_ROW_LENGTH, 0);
                       #endif
                    }
                };

                if (needFullUpload && ! snap->texPixels.empty() && snap->texPixels.size() >= requiredPixels)
                {
                    const bool hadTex = (gpu.glTex != 0);
                    if (! hadTex)
                        glGenTextures (1, &gpu.glTex);
                    if (gpu.glTex != 0)
                    {
                        Y2K_DIAG_PHASE ("gl:TexImage2D (module texture upload)");
                        const ScopedUnpackReset unpackGuard;
                        juce::ignoreUnused (unpackGuard);
                        glBindTexture (GL_TEXTURE_2D, gpu.glTex);
                        if (hadTex && gpu.glTexW == snap->texW && gpu.glTexH == snap->texH)
                        {
                            glTexSubImage2D (GL_TEXTURE_2D, 0, 0, 0,
                                             snap->texW, snap->texH,
                                             GL_BGRA, GL_UNSIGNED_BYTE, snap->texPixels.data());
                        }
                        else
                        {
                            glTexImage2D (GL_TEXTURE_2D, 0, GL_RGBA8,
                                          snap->texW, snap->texH, 0,
                                          GL_BGRA, GL_UNSIGNED_BYTE, snap->texPixels.data());
                            gpu.glTexW = snap->texW;
                            gpu.glTexH = snap->texH;
                            gpu.glTexFilter = 0;
                            gpu.glTexWrapT  = 0;
                        }
                        if (gpu.glTexFilter != texFilter || gpu.glTexWrapT != wrapT)
                        {
                            glTexParameteri (GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, texFilter);
                            glTexParameteri (GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, texFilter);
                            glTexParameteri (GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
                            glTexParameteri (GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, wrapT);
                            gpu.glTexFilter = texFilter;
                            gpu.glTexWrapT  = wrapT;
                        }
                        glBindTexture (GL_TEXTURE_2D, 0);
                        mod.glTexUploadedGen.store (snap->texDataGen, std::memory_order_release);
                    }
                }
                else if (needUpload && ! needFullUpload && ! snap->texRowPatches.empty()
                         && gpu.glTex != 0 && gpu.glTexW == snap->texW && gpu.glTexH == snap->texH)
                {
                    Y2K_DIAG_PHASE ("gl:TexSubImage2D (module incremental patch)");
                    const ScopedUnpackReset unpackGuard;
                    juce::ignoreUnused (unpackGuard);
                    glBindTexture (GL_TEXTURE_2D, gpu.glTex);
                    for (const auto& patch : snap->texRowPatches)
                    {
                        if (patch.rowCount > 0 && patch.rowStart >= 0
                            && patch.rowStart + patch.rowCount <= snap->texH
                            && patch.pixels.size() >= (size_t) snap->texW * (size_t) patch.rowCount)
                        {
                            glTexSubImage2D (GL_TEXTURE_2D, 0, 0, patch.rowStart,
                                             snap->texW, patch.rowCount,
                                             GL_BGRA, GL_UNSIGNED_BYTE, patch.pixels.data());
                        }
                    }
                    if (gpu.glTexFilter != texFilter || gpu.glTexWrapT != wrapT)
                    {
                        glTexParameteri (GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, texFilter);
                        glTexParameteri (GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, texFilter);
                        glTexParameteri (GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
                        glTexParameteri (GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, wrapT);
                        gpu.glTexFilter = texFilter;
                        gpu.glTexWrapT  = wrapT;
                    }
                    glBindTexture (GL_TEXTURE_2D, 0);
                    mod.glTexUploadedGen.store (snap->texDataGen, std::memory_order_release);
                }

                if (gpu.glTex != 0 && gpu.glTexW == snap->texW && gpu.glTexH == snap->texH)
                {
                    if (snap->texPremultiplied)
                        glBlendFunc (GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
                    drawTexQuad (gpu.glTex, snap->texTargetRect, snap->texScrollU, snap->texWinW,
                                 snap->texTransposed, snap->texSwapXY);
                    if (snap->texPremultiplied)
                        glBlendFuncSeparate (GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
                    shader_->use();
                }
            }
            glDisable (GL_SCISSOR_TEST);
            diagCheckGl ("direct-draw");
        }

        if (! skinTokens.isChromaKey && ! isTransparentBackdrop
            && skinTokens.hasCanvasFx() && skinFxShader_ != nullptr)
        {
            const auto fxRect = ! snap->fxRect.isEmpty()
                                    ? snap->fxRect
                                    : (! snap->canvasLocal.isEmpty() ? snap->canvasLocal : snap->texTargetRect);
            if (fxRect.getWidth() > 2 && fxRect.getHeight() > 2)
            {
                applyHostScissor();
                drawSkinFxQuad (fxRect);
                glDisable (GL_SCISSOR_TEST);
                shader_->use();
                glBlendFuncSeparate (GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
                diagCheckGl ("skin-fx");
            }
        }

        if (! isTransparentBackdrop && glassFrame
            && PinkXP::Liquid::spacious (mod.getLocalBounds()))
        {
            const auto pos = hostComponent.getLocalPoint (&mod, juce::Point<int>());
            const auto title = PinkXP::Liquid::titleBounds (mod.getLocalBounds());
            auto sample = ! snap->canvasLocal.isEmpty() ? snap->canvasLocal : snap->texTargetRect;
            if (sample.isEmpty()) sample = mod.getContentBounds();
            sample = sample.getIntersection (mod.getContentBounds());
            if (sample.getHeight() > 0)
            {
                sample.setHeight (juce::jmin (sample.getHeight(), title.getHeight() * 2));
                const auto src = GlLiquidLens::toPixels (sample + pos, dpiScale, hostPhysH);
                const auto dst = GlLiquidLens::toPixels (title + pos, dpiScale, hostPhysH);
                if (outerClip.isEmpty() || (outerClip.contains (src) && outerClip.contains (dst)))
                    drawLens (src, dst, vw, vh, false);
            }
        }

        if (needUpload)
            gpu.lastUploadedVersion = snap->version;

        if (! mod.glDirectActive.load (std::memory_order_acquire))
        {
            mod.glDirectActive.store (true, std::memory_order_release);
            mod.forceRepaintImmediate();
        }

        mod.diagSetVisible (true);
    }

    // 任意线程可调用：标记离场模块，下一帧或上下文关闭时在 GL 线程安全释放其 GPU 对象
    void scheduleReleaseModule (juce::uint64 resourceKey)
    {
        const juce::SpinLock::ScopedLockType sl (pendingReleaseLock_);
        pendingReleases_.push_back (resourceKey);
    }

    // GL 线程：回收所有待释放模块的 GPU 对象
    void flushPendingReleases()
    {
        std::vector<juce::uint64> toFree;
        {
            const juce::SpinLock::ScopedLockType sl (pendingReleaseLock_);
            if (pendingReleases_.empty())
                return;
            toFree.swap (pendingReleases_);
        }

        for (auto key : toFree)
        {
            auto it = moduleStates_.find (key);
            if (it != moduleStates_.end())
            {
                deleteModuleGpuState (it->second);
                moduleStates_.erase (it);
            }
        }
    }

    // GL 线程：仅保留当前仍在宿主树中的模块 GPU 状态，自动回收已关闭/切预设移除模块的 VBO/FBO/纹理
    void retainOnlyKeys (const juce::uint64* liveKeys, size_t count)
    {
        if (moduleStates_.empty())
            return;
        for (auto it = moduleStates_.begin(); it != moduleStates_.end(); )
        {
            bool alive = false;
            for (size_t i = 0; i < count; ++i)
            {
                if (liveKeys[i] == it->first) { alive = true; break; }
            }
            if (! alive)
            {
                deleteModuleGpuState (it->second);
                it = moduleStates_.erase (it);
            }
            else
            {
                ++it;
            }
        }
    }

    // GL 线程（openGLContextClosing）：释放本上下文拥有的全部 GL 对象
    void drawPresetLens (juce::Rectangle<int> area, float scale, int vw, int vh)
    {
        const auto px = GlLiquidLens::toPixels (area, scale, vh);
        drawLens (px, px, vw, vh, true);
    }

    void releaseAll()
    {
        using namespace juce::gl;
        lens_.release();

        if (vao_ != 0)     { glDeleteVertexArrays (1, &vao_);     vao_ = 0; }
        if (quadVbo_ != 0) { glDeleteBuffers (1, &quadVbo_);      quadVbo_ = 0; }
        quadVboCapBytes_ = 0;
        quadVboOffset_   = 0;
        inFrameBatch_    = false;

        for (auto& kv : moduleStates_)
            deleteModuleGpuState (kv.second);
        moduleStates_.clear();

        {
            const juce::SpinLock::ScopedLockType sl (pendingReleaseLock_);
            pendingReleases_.clear();
        }

        transformUniform_.reset();
        ndcUniform_.reset();
        snapUniform_.reset();
        shader_.reset();

        texTransformUniform_.reset();
        texNdcUniform_.reset();
        texWindowUniform_.reset();
        texShader_.reset();

        resetSkinFxShader();

        glReady_     = false;
        initChecked_ = false;
        blitProbed_  = false;
        blitBroken_  = false;
    }

private:
    GlLiquidLens lens_;

    void drawLens (juce::Rectangle<int> src, juce::Rectangle<int> dest, int vw, int vh, bool banner)
    {
        using namespace juce::gl;
        const juce::Rectangle<int> viewport (vw, vh);
        if (! isReady() || src.isEmpty() || dest.isEmpty() || ! viewport.contains (src) || ! viewport.contains (dest))
            return;

        glBindFramebuffer (GL_FRAMEBUFFER, targetFbo_);
        if (! lens_.prepare (src, dest, banner)) return;
        glViewport (0, 0, vw, vh);
        glDisable (GL_SCISSOR_TEST);
        glBindVertexArray (vao_);
        const float l = 2.f * (float) dest.getX() / (float) vw - 1.f;
        const float r = 2.f * (float) dest.getRight() / (float) vw - 1.f;
        const float b = 2.f * (float) dest.getY() / (float) vh - 1.f;
        const float t = 2.f * (float) dest.getBottom() / (float) vh - 1.f;
        const float strip[] = { l, b, 0, 0, r, b, 1, 0, l, t, 0, 1, r, t, 1, 1 };
        const auto offset = streamQuadBytes (strip, sizeof (strip));
        glVertexAttribPointer (0, 2, GL_FLOAT, GL_FALSE, 16, (const void*) (uintptr_t) offset);
        glVertexAttribPointer (1, 2, GL_FLOAT, GL_FALSE, 16, (const void*) (uintptr_t) (offset + 8u));
        glEnableVertexAttribArray (0);
        glEnableVertexAttribArray (1);
        glDrawArrays (GL_TRIANGLE_STRIP, 0, 4);
        glDisableVertexAttribArray (0);
        glDisableVertexAttribArray (1);
        glBindTexture (GL_TEXTURE_2D, 0);
        shader_->use();

    }

    struct ModuleGpuState
    {
        unsigned     glVbo = 0;
        size_t       glVboCapBytes = 0;
        int          glVboLowUsageFrames = 0;
        unsigned     glFbo = 0, glFboTex = 0;
        bool         glFboTransparent = false;
        int          glFboW = 0, glFboH = 0;
        unsigned     glTex = 0;
        int          glTexW = 0, glTexH = 0;
        int          glTexFilter = 0, glTexWrapT = 0;
        unsigned     glTrailFbo[3] { 0, 0, 0 };
        unsigned     glTrailTex[3] { 0, 0, 0 };
        int          glTrailW = 0, glTrailH = 0;
        bool         glTrailCleared[3] { true, true, true };
        juce::uint64 lastUploadedVersion = 0;
    };

    // GL 线程（须已绑定 gpu.glVbo 到 GL_ARRAY_BUFFER）：
    //   按 4KB 桶粒度复用 VBO 容量并走 GL_STREAM_DRAW orphaning + glBufferSubData，
    //   避免驱动管线同步等待与每帧变长分配导致的内存桶抖动；超 256KB 且持续 120 帧
    //   使用率低于 25% 时自动回缩释放显存。
    static void uploadModuleVbo (ModuleGpuState& gpu, const std::vector<float>& vertices)
    {
        using namespace juce::gl;
        if (vertices.empty())
            return;

        const size_t bytes = vertices.size() * sizeof (float);
        static constexpr size_t kMinVboBytes    = 4096u;
        static constexpr size_t kShrinkMinBytes = 256u * 1024u;
        static constexpr int    kShrinkDelay    = 120;

        auto roundUp4k = [] (size_t sz) noexcept -> size_t
        {
            if (sz < kMinVboBytes)
                sz = kMinVboBytes;
            return (sz + 4095u) & ~size_t (4095u);
        };

        if (bytes > gpu.glVboCapBytes)
        {
            gpu.glVboCapBytes = roundUp4k (bytes + (bytes >> 2));
            gpu.glVboLowUsageFrames = 0;
        }
        else if (gpu.glVboCapBytes > kShrinkMinBytes && bytes < (gpu.glVboCapBytes >> 2))
        {
            if (++gpu.glVboLowUsageFrames >= kShrinkDelay)
            {
                gpu.glVboCapBytes = roundUp4k (bytes + (bytes >> 1));
                gpu.glVboLowUsageFrames = 0;
            }
        }
        else
        {
            gpu.glVboLowUsageFrames = 0;
        }

        glBufferData (GL_ARRAY_BUFFER, (GLsizeiptr) gpu.glVboCapBytes, nullptr, GL_STREAM_DRAW);
        glBufferSubData (GL_ARRAY_BUFFER, 0, (GLsizeiptr) bytes, vertices.data());
    }

    void deleteModuleGpuState (ModuleGpuState& st)
    {
        using namespace juce::gl;
        if (st.glVbo != 0) { glDeleteBuffers (1, &st.glVbo); st.glVbo = 0; }
        st.glVboCapBytes = 0;
        st.glVboLowUsageFrames = 0;
        if (st.glFbo != 0)
        {
            glDeleteFramebuffers (1, &st.glFbo);
            glDeleteTextures (1, &st.glFboTex);
            st.glFbo = 0;
            st.glFboTex = 0;
            st.glFboW = 0;
            st.glFboH = 0;
        }
        for (int li = 0; li < 3; ++li)
        {
            if (st.glTrailFbo[li] != 0)
            {
                glDeleteFramebuffers (1, &st.glTrailFbo[li]);
                glDeleteTextures (1, &st.glTrailTex[li]);
                st.glTrailFbo[li] = 0;
                st.glTrailTex[li] = 0;
            }
            st.glTrailCleared[li] = true;
        }
        st.glTrailW = 0;
        st.glTrailH = 0;
        if (st.glTex != 0) { glDeleteTextures (1, &st.glTex); st.glTex = 0; }
        st.glTexW = 0;
        st.glTexH = 0;
        st.glTexFilter = 0;
        st.glTexWrapT  = 0;
        st.lastUploadedVersion = 0;
    }

    // 4KB 流式环形 quad VBO：避免同帧多次 glBufferData 覆盖在途 quadVbo_ 引发隐式 GPU 同步等待
    size_t streamQuadBytes (const void* data, size_t bytes)
    {
        using namespace juce::gl;
        static constexpr size_t kQuadRingBytes = 4096u;
        const size_t aligned = (bytes + 31u) & ~size_t (31u);
        glBindBuffer (GL_ARRAY_BUFFER, quadVbo_);
        if (quadVboCapBytes_ < kQuadRingBytes || quadVboOffset_ + aligned > quadVboCapBytes_)
        {
            quadVboCapBytes_ = juce::jmax (kQuadRingBytes, aligned);
            glBufferData (GL_ARRAY_BUFFER, (GLsizeiptr) quadVboCapBytes_, nullptr, GL_STREAM_DRAW);
            quadVboOffset_ = 0;
        }
        const size_t off = quadVboOffset_;
        glBufferSubData (GL_ARRAY_BUFFER, (GLintptr) off, (GLsizeiptr) bytes, data);
        quadVboOffset_ += aligned;
        return off;
    }

    void resetSkinFxShader()
    {
        fxTransformUniform_.reset();
        fxNdcUniform_.reset();
        fxParamsUniform_.reset();
        fxTintUniform_.reset();
        fxRectSizeUniform_.reset();
        skinFxShader_.reset();
        fxPosAttrib_ = -1;
        fxUvAttrib_  = -1;
    }

    std::unordered_map<juce::uint64, ModuleGpuState> moduleStates_;
    juce::SpinLock pendingReleaseLock_;
    std::vector<juce::uint64> pendingReleases_;

    std::unique_ptr<juce::OpenGLShaderProgram>          shader_;
    std::unique_ptr<juce::OpenGLShaderProgram::Uniform> transformUniform_;
    std::unique_ptr<juce::OpenGLShaderProgram::Uniform> ndcUniform_;
    std::unique_ptr<juce::OpenGLShaderProgram::Uniform> snapUniform_;

    std::unique_ptr<juce::OpenGLShaderProgram>          texShader_;
    std::unique_ptr<juce::OpenGLShaderProgram::Uniform> texTransformUniform_;
    std::unique_ptr<juce::OpenGLShaderProgram::Uniform> texNdcUniform_;
    std::unique_ptr<juce::OpenGLShaderProgram::Uniform> texWindowUniform_;

    std::unique_ptr<juce::OpenGLShaderProgram>          skinFxShader_;
    std::unique_ptr<juce::OpenGLShaderProgram::Uniform> fxTransformUniform_;
    std::unique_ptr<juce::OpenGLShaderProgram::Uniform> fxNdcUniform_;
    std::unique_ptr<juce::OpenGLShaderProgram::Uniform> fxParamsUniform_;
    std::unique_ptr<juce::OpenGLShaderProgram::Uniform> fxTintUniform_;
    std::unique_ptr<juce::OpenGLShaderProgram::Uniform> fxRectSizeUniform_;

    unsigned int vao_       = 0;
    unsigned int quadVbo_   = 0;
    size_t       quadVboCapBytes_ = 0;
    size_t       quadVboOffset_   = 0;
    unsigned int targetFbo_ = 0;
    bool         inFrameBatch_ = false;
    int posAttrib_ = 0, colAttrib_ = 1;
    int texPosAttrib_ = 0, texUvAttrib_ = 1;
    int fxPosAttrib_ = -1, fxUvAttrib_ = -1;
    int maxTexSize_  = 4096;

    bool initChecked_ = false;
    bool glReady_     = false;
    bool blitProbed_  = false;
    bool blitBroken_  = false;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (GlDirectRenderer)
};
