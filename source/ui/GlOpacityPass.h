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

            // 运行于 renderOpenGLPostComponentBuffer() 末尾（紧贴 SwapBuffers 之前）：
            // 避免每帧执行 17 次同步 glGet*/glIsEnabled 驱动状态回读；
            // 直接设置所需混合管线状态，绘制完单三角形后复位为干净默认态。
            glBindFramebuffer (GL_DRAW_FRAMEBUFFER, ctx.getFrameBufferID());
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

            glBindVertexArray (0);
            glUseProgram (0);
            glBlendColor (0.0f, 0.0f, 0.0f, 0.0f);
            glBlendFuncSeparate (GL_ONE, GL_ONE_MINUS_SRC_ALPHA,
                                 GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
            glDisable (GL_BLEND);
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
