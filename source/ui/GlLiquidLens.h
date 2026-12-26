#pragma once

#include <juce_opengl/juce_opengl.h>

// One scratch texture per GL context, independent of the meter atlas and trail buffers.
// All calls including release() run on the owning render thread with that context current.
class GlLiquidLens
{
public:
    using Rect = juce::Rectangle<int>;

    static Rect toPixels (Rect logical, float scale, int viewportHeight)
    {
        const auto r = (logical.toFloat() * scale).toNearestIntEdges();
        return r.withY (viewportHeight - r.getBottom());
    }

    bool prepare (Rect source, Rect dest, bool banner)
    {
        using namespace juce::gl;
        if (source.isEmpty() || dest.isEmpty())
            return false;
        if (! tried)
        {
            auto* context = juce::OpenGLContext::getCurrentContext();
            if (context == nullptr) return false;
            tried = true;
            init (*context);
        }
        if (program == nullptr) return false;

        glActiveTexture (GL_TEXTURE0);
        glBindTexture (GL_TEXTURE_2D, texture);
        if (source.getWidth() > width || source.getHeight() > height)
        {
            width = std::max (width, (source.getWidth() + 127) & ~127);
            height = std::max (height, (source.getHeight() + 15) & ~15);
            glBindBuffer (GL_PIXEL_UNPACK_BUFFER, 0);
            glTexImage2D (GL_TEXTURE_2D, 0, GL_RGBA8, width, height, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
        }
        // Read just the covered strip, GPU to GPU. Never read back audio visualisation pixels to the CPU.
        glCopyTexSubImage2D (GL_TEXTURE_2D, 0, 0, 0, source.getX(), source.getY(),
                            source.getWidth(), source.getHeight());
        program->use();
        glUniform4f (region, (float) source.getWidth(), (float) source.getHeight(),
                     1.f / (float) width, 1.f / (float) height);
        glUniform3f (shape, (float) dest.getWidth(), (float) dest.getHeight(), banner ? 1.f : 0.f);
        return true;
    }

    void release()
    {
        if (texture != 0) juce::gl::glDeleteTextures (1, &texture);
        program.reset();
        tried = false;
        width = height = 0;
        texture = 0;
    }

private:
    void init (juce::OpenGLContext& context)
    {
        using namespace juce::gl;
        // Premultiplied UI text and the specular rim are composited later by JUCE.
        // The shader only acts on the direct-rendered image under the glass.
        constexpr auto vs = R"glsl(
            attribute vec2 position;
            attribute vec2 texCoord;
            varying vec2 uv;
            void main() {
                gl_Position = vec4 (position, 0.0, 1.0);
                uv = texCoord;
            }
        )glsl";
        constexpr auto fs = R"glsl(
            uniform sampler2D imageUnder;
            uniform vec4 region;
            uniform vec3 shape;
            varying vec2 uv;
            vec3 sampleAt (vec2 p) {
                vec2 tc = clamp (p, vec2 (0.5), region.xy - vec2 (0.5)) * region.zw;
                return texture2D (imageUnder, tc).rgb;
            }
            void main() {
                vec2 p = uv * shape.xy;
                float h = shape.y;
                bool banner = shape.z > 0.5;
                float r = h * 0.5;
                vec2 n = p - vec2 (clamp (p.x, r, shape.x - r), r);
                float len = length (n);
                float depth = r - len;
                if ((banner || p.y > r) && depth < 0.6) discard;
                float bend = clamp (1.0 - depth / (0.25 * h), 0.0, 1.0);
                p -= n * (bend * bend * h * 0.38 / max (1.0, len));
                // The lip of the title reflects the upper rows of its own plot.
                if (!banner) p.y = h - p.y;
                vec2 coord = p * region.xy / shape.xy;
                float radius = h * (banner ? 0.041 : 0.105);
                vec2 d = vec2 (radius, 0.0);
                vec3 light = sampleAt (coord) * 0.28
                           + (sampleAt (coord + d) + sampleAt (coord - d)
                            + sampleAt (coord + d.yx) + sampleAt (coord - d.yx)) * 0.18;
                gl_FragColor = vec4 (light, 1.0);
            }
        )glsl";
        auto shader = std::make_unique<juce::OpenGLShaderProgram> (context);
        if (! shader->addVertexShader (juce::OpenGLHelpers::translateVertexShaderToV3 (vs))
            || ! shader->addFragmentShader (juce::OpenGLHelpers::translateFragmentShaderToV3 (fs)))
            return;
        const auto id = shader->getProgramID();
        glBindAttribLocation (id, 0, "position");
        glBindAttribLocation (id, 1, "texCoord");
        if (! shader->link()) return;

        region = glGetUniformLocation (id, "region");
        shape = glGetUniformLocation (id, "shape");
        glGenTextures (1, &texture);
        glActiveTexture (GL_TEXTURE0);
        glBindTexture (GL_TEXTURE_2D, texture);
        glTexParameteri (GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri (GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri (GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri (GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        program = std::move (shader);
    }

    std::unique_ptr<juce::OpenGLShaderProgram> program;
    unsigned int texture = 0;
    int region = -1, shape = -1, width = 0, height = 0;
    bool tried = false;
};
