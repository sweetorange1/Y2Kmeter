#pragma once

// ==========================================================
// GlOpacityPass —— 透明 / 透明穿底模式整帧透明度 GPU 后处理
//
//   运行位置：OpenGLRenderer::renderOpenGLPostComponentBuffer() 末尾
//   （位于 drawComponentBuffer() 与 ToyBox GL 批渲染之后、SwapBuffers 之前）。
//   原理：
//     · Windows DWM 硬件透明（PFD_SUPPORT_COMPOSITION）下，FBO 0 存的是
//       premultiplied RGBA 像素（R*A, G*A, B*A, A）。
//     · 利用固定管线混合 glBlendFunc(GL_ZERO, GL_CONSTANT_ALPHA) +
//       glBlendColor(0, 0, 0, opacity) 绘制一个全屏大三角形，单次 draw call
//       同时缩放 FBO 0 的 RGB 与 A：
//           dst_out = dst * opacity = (R*A*op, G*A*op, B*A*op, A*op)
//     · 零纹理拷贝、零 FBO 切换、零 CPU 负载、不触碰 WS_EX_LAYERED /
//       SetLayeredWindowAttributes，完整保留 60-120 FPS 硬件透明管线。
// ==========================================================

#include <JuceHeader.h>
#include <juce_opengl/juce_opengl.h>

#include <memory>

namespace y2k::ui
{
    class GlOpacityPass
    {
    public:
        GlOpacityPass() = default;

        // 在当前绑定 GL 上下文的 renderOpenGLPostComponentBuffer() 末尾调用
        void apply (juce::OpenGLContext& ctx, float opacity)
        {
            using namespace juce::gl;

            if (opacity >= 0.999f)
                return;

            const float clamped = juce::jlimit (0.05f, 1.0f, opacity);
            if (! ensureInitialised (ctx))
                return;

            struct GlStateGuard
            {
                GLint prevDrawFbo = 0;
                GLint prevVao = 0, prevVbo = 0, prevProg = 0;
                GLint prevBlendSrcRgb = GL_ONE, prevBlendDstRgb = GL_ZERO;
                GLint prevBlendSrcA   = GL_ONE, prevBlendDstA   = GL_ZERO;
                GLint prevBlendEqRgb  = GL_FUNC_ADD, prevBlendEqA = GL_FUNC_ADD;
                GLfloat prevBlendColor[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
                GLboolean prevBlend = GL_FALSE, prevScissor = GL_FALSE;
                GLboolean prevDepth = GL_FALSE, prevCull = GL_FALSE, prevSrgb = GL_FALSE;
                GLboolean prevColorMask[4] = { GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE };

                GlStateGuard() noexcept
                {
                    glGetIntegerv (GL_DRAW_FRAMEBUFFER_BINDING, &prevDrawFbo);
                    glGetIntegerv (GL_VERTEX_ARRAY_BINDING,     &prevVao);
                    glGetIntegerv (GL_ARRAY_BUFFER_BINDING,     &prevVbo);
                    glGetIntegerv (GL_CURRENT_PROGRAM,          &prevProg);
                    glGetIntegerv (GL_BLEND_SRC_RGB,            &prevBlendSrcRgb);
                    glGetIntegerv (GL_BLEND_DST_RGB,            &prevBlendDstRgb);
                    glGetIntegerv (GL_BLEND_SRC_ALPHA,          &prevBlendSrcA);
                    glGetIntegerv (GL_BLEND_DST_ALPHA,          &prevBlendDstA);
                    glGetIntegerv (GL_BLEND_EQUATION_RGB,       &prevBlendEqRgb);
                    glGetIntegerv (GL_BLEND_EQUATION_ALPHA,     &prevBlendEqA);
                    glGetFloatv   (GL_BLEND_COLOR,              prevBlendColor);
                    prevBlend   = glIsEnabled (GL_BLEND);
                    prevScissor = glIsEnabled (GL_SCISSOR_TEST);
                    prevDepth   = glIsEnabled (GL_DEPTH_TEST);
                    prevCull    = glIsEnabled (GL_CULL_FACE);
                    prevSrgb    = glIsEnabled (GL_FRAMEBUFFER_SRGB);
                    glGetBooleanv (GL_COLOR_WRITEMASK, prevColorMask);
                }

                ~GlStateGuard() noexcept
                {
                    glBindFramebuffer (GL_DRAW_FRAMEBUFFER, (GLuint) prevDrawFbo);
                    glBindVertexArray ((GLuint) prevVao);
                    glBindBuffer (GL_ARRAY_BUFFER, (GLuint) prevVbo);
                    glUseProgram ((GLuint) prevProg);
                    if (prevBlend)   glEnable (GL_BLEND);            else glDisable (GL_BLEND);
                    if (prevScissor) glEnable (GL_SCISSOR_TEST);     else glDisable (GL_SCISSOR_TEST);
                    if (prevDepth)   glEnable (GL_DEPTH_TEST);       else glDisable (GL_DEPTH_TEST);
                    if (prevCull)    glEnable (GL_CULL_FACE);        else glDisable (GL_CULL_FACE);
                    if (prevSrgb)    glEnable (GL_FRAMEBUFFER_SRGB); else glDisable (GL_FRAMEBUFFER_SRGB);
                    glBlendColor (prevBlendColor[0], prevBlendColor[1], prevBlendColor[2], prevBlendColor[3]);
                    glBlendFuncSeparate ((GLenum) prevBlendSrcRgb, (GLenum) prevBlendDstRgb,
                                         (GLenum) prevBlendSrcA,   (GLenum) prevBlendDstA);
                    glBlendEquationSeparate ((GLenum) prevBlendEqRgb, (GLenum) prevBlendEqA);
                    glColorMask (prevColorMask[0], prevColorMask[1], prevColorMask[2], prevColorMask[3]);
                }
            } guard;

            glBindFramebuffer (GL_DRAW_FRAMEBUFFER, 0);
            glDisable (GL_SCISSOR_TEST);
            glDisable (GL_DEPTH_TEST);
            glDisable (GL_CULL_FACE);
            glDisable (GL_FRAMEBUFFER_SRGB);
            glColorMask (GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);

            glEnable (GL_BLEND);
            glBlendEquationSeparate (GL_FUNC_ADD, GL_FUNC_ADD);
            glBlendColor (0.0f, 0.0f, 0.0f, clamped);
            glBlendFuncSeparate (GL_ZERO, GL_CONSTANT_ALPHA,
                                 GL_ZERO, GL_CONSTANT_ALPHA);

            glUseProgram (shader_->getProgramID());
            glBindVertexArray (vao_);
            glDrawArrays (GL_TRIANGLES, 0, 3);
        }

        // 在 openGLContextClosing() 中调用，释放全部 GL 对象
        void release() noexcept
        {
            using namespace juce::gl;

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
                "void main()\n"
                "{\n"
                "  gl_Position = vec4(aPos, 0.0, 1.0);\n"
                "}\n";

            static const char* kFrag =
                "void main()\n"
                "{\n"
                "  gl_FragColor = vec4(0.0, 0.0, 0.0, 0.0);\n"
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
            if (aPosLoc < 0)
            {
                shader_.reset();
                ready_ = false;
                return false;
            }

            GLint prevVao = 0, prevVbo = 0;
            glGetIntegerv (GL_VERTEX_ARRAY_BINDING, &prevVao);
            glGetIntegerv (GL_ARRAY_BUFFER_BINDING, &prevVbo);

            static constexpr float kFullscreenTri[6] = {
                -1.0f, -1.0f,
                 3.0f, -1.0f,
                -1.0f,  3.0f
            };

            glGenVertexArrays (1, &vao_);
            glGenBuffers (1, &vbo_);
            glBindVertexArray (vao_);
            glBindBuffer (GL_ARRAY_BUFFER, vbo_);
            glBufferData (GL_ARRAY_BUFFER, sizeof (kFullscreenTri), kFullscreenTri, GL_STATIC_DRAW);
            glEnableVertexAttribArray ((GLuint) aPosLoc);
            glVertexAttribPointer ((GLuint) aPosLoc, 2, GL_FLOAT, GL_FALSE, 2 * sizeof (float), nullptr);

            glBindVertexArray ((GLuint) prevVao);
            glBindBuffer (GL_ARRAY_BUFFER, (GLuint) prevVbo);

            ready_ = (vao_ != 0 && vbo_ != 0);
            return ready_;
        }

        std::unique_ptr<juce::OpenGLShaderProgram> shader_;
        GLuint vao_ = 0;
        GLuint vbo_ = 0;
        bool initChecked_ = false;
        bool ready_       = false;
    };
} // namespace y2k::ui
