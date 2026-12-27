// Draw directly into JUCE's current GL target. The geometry is the very same
// Shape used by Raster, hit testing and the glints. Evaluating the implicit
// surface in screen space keeps the outer silhouette AND narrow reflections
// sharp at arbitrary DPI without uploading a screen-sized image every frame.
namespace liquid_chrome
{
static_assert (maxStamps == 48, "Keep the shader's kernel and depth arrays in sync");
static constexpr const char* chromeFragment = R"glsl(
uniform vec4 screenBounds;
uniform vec4 origin;      // panel origin in the host, dimensions in device pixels
uniform vec4 surface;     // centre, inverse scale, tilt
uniform vec4 kernels[48]; // centre and reciprocal radii
uniform float depths[48];
uniform ivec4 ranges;     // stamp count, first ring stamp, ring end, vertical
uniform vec4 lighting;    // phase, tilt, beam, highlight
uniform vec4 finish;      // map id, rim power, sheen, transparent
uniform vec3 sky, haze, whiteLight, rimLight, neon;
uniform vec4 stars;
uniform int fine;
uniform sampler2D spectrum;
uniform vec4 gesture;     // centre and displacement
uniform vec4 flow;        // step, integration count, falloff
uniform vec2 wave;        // amplitude, radius

vec2 reverseStep(vec2 p)
{
    float h = 1.0/(1.0 + flow.w*dot(p,p));
    float curl = (flow.x*p.y - flow.y*p.x)*4.0*flow.w*h*h*h;
    return flow.xy*(1.0-h*h) + vec2(p.y,-p.x)*curl;
}

float pow18(float x)
{
    float y = x*x;
    float z = y*y;
    z *= z;
    return z*z*y;
}

vec3 lookup(float i)
{
    return texture2D(spectrum, vec2((i+0.5)/2048.0,0.5)).rgb;
}

void main()
{
    // Re-clipping a damaged region can tessellate the same rectangle
    // differently. Re-anchor to device pixel centres to avoid crawling stars.
    vec2 pixel = floor(pixelPos) + 0.5 + screenBounds.xy - origin.xy;
    vec2 coord = (pixel - surface.xy)*surface.z;
    vec2 p = coord;
    if (flow.z > 0.0)
    {
        p -= gesture.xy + gesture.zw;
        for (int j = 0; j < int(flow.z); ++j)
            p += reverseStep(p+reverseStep(p)*0.5);
        p += gesture.xy;
    }
    // Derivatives must execute before any fragments can exit the shader.
    vec2 du = dFdx(p)/surface.z, dv = -dFdy(p)/surface.z;
    vec4 f = vec4(0.0), belt = vec4(0.0);
    for (int i = 0; i < ranges.x; ++i)
    {
        vec4 kernel = kernels[i];
        vec2 d = (p-kernel.xy)*kernel.zw;
        float r2 = dot(d,d);
        if (r2 > 6.4) continue;
        vec4 stamp = vec4(1.0, d*kernel.zw, depths[i])*exp((1.0-r2)*1.7);
        if (i >= ranges.y && i < ranges.z) belt += stamp;
        else f += stamp;
    }
    if (ranges.y >= 0)
    {
        float side = ranges.w != 0 ? -p.x-surface.w*p.y : p.y-surface.w*p.x;
        if ((side>0.0 && belt.x>=1.0) || (f.x<1.0 && belt.x>f.x)) f=belt;
    }
    vec3 bg = sky + haze*max(0.0,1.0-coord.y*coord.y*1.30-coord.x*coord.x*0.27);
    if (f.x < 0.4)
    {
        if (stars.a>0.0 && bg.r+bg.g+bg.b < 72.0/255.0)
        {
            vec2 xy = abs(pixel/origin.zw-0.5);
            vec3 hash = fract(floor(pixel).xyx*vec3(0.1031,0.1030,0.0973));
            hash += dot(hash,hash.yzx+33.33);
            if ((xy.x>=0.33 || xy.y>=0.43) && fract((hash.x+hash.y)*hash.z)<stars.a)
                bg = stars.rgb;
        }
        gl_FragColor = vec4(bg,1.0)*(1.0-finish.w)*pixelAlpha;
        // Fine detail uses derivatives across the complete fragment quad.
        if (fine == 0) return;
    }
    vec2 v = f.yz;
    if (wave.x>0.0)
    {
        vec2 delta = p-gesture.xy;
        float radius = sqrt(dot(delta,delta)+1.0e-7);
        float q = radius-wave.y;
        float envelope = max(0.0,1.0-abs(q)*3.0);
        v += delta*(sin(25.0*q)*wave.x*envelope*envelope*sqrt(f.w*f.x)*0.6/radius);
    }
    if (flow.z>0.0) v = vec2(dot(du,v),dot(dv,v));
    float normal2 = dot(v,v);
    float coverage = clamp(0.5+(f.x-1.0)*0.295/(surface.z*sqrt(normal2+1.e-8)),0.0,1.0);
    float a = clamp(f.x,1.0,22.328125);
    float nz2 = (a*log(a)/1.7)*f.w;
    float norm = 1.0/(normal2+nz2+1.e-10);
    vec2 xy = v*vec2(2.0,-2.0)*sqrt(nz2)*norm;
    float x = xy.x, y = xy.y, z = nz2*norm*2.0-1.0;
    float cycle = finish.x==1.0 ? 0.13 : (finish.x==2.0 ? 0.06 : 0.101);
    float t = y+lighting.y*x+cycle*sin(5.0*x+2.0*z+lighting.x)+0.08*cos(5.0*z-2.0*y);
    float light = 1024.0*clamp(0.5+0.49*t,0.0,1.0);
    vec3 colour = lookup(light);
    if (fine != 0)
    {
        // Integrate highlights over the pixel footprint, not across the
        // silhouette. Keep the artist's sharp strip lights at low curvature.
        float radius = min(20.0, fwidth(light)*0.33);
        if (f.x < 0.4) return;
        colour = colour*0.4 + (lookup(max(0.0,light-radius))+lookup(min(1024.0,light+radius)))*0.3;
    }
    float rim = 1.0-sqrt(nz2*norm);
    float hot = pow18(clamp(0.43*x+0.79*y+0.44*z,0.0,1.0));
    float strip = pow18(max(0.0,1.0-1.6*abs(x-0.36*y+0.35*z+0.19)))*clamp(z+0.3,0.0,1.0);
    float sweep = pow18(max(0.0,1.0-2.1*abs(x+lighting.z-0.28*y)));
    if (finish.x==3.0)
    {
        float line = pow18(max(0.0,1.0-0.69*abs(t+0.104)));
        colour = colour*0.18+rimLight*(0.075*hot+0.64*line+0.22*rim);
    }
    else if (finish.x==4.0)
    {
        float phase = float(int(256.0*(0.64*z+0.19*x+0.25*y+0.11*lighting.x)));
        colour = colour*0.57+lookup(1025.0+mod(phase,256.0))*(0.28+0.306*(colour.r+colour.g+colour.b));
    }
    else if (finish.x==5.0)
    {
        float diffuse = clamp(0.52+0.18*y-0.14*x+0.33*z,0.0,1.0);
        colour = mix(rimLight,whiteLight,diffuse)*(0.52+0.41*diffuse)+colour*0.13+neon*(0.18*rim);
    }
    vec3 metal = colour*(0.58+0.42*clamp(z*3.0+0.6,0.0,1.0))+rimLight*(rim*rim*rim*finish.y)
               + whiteLight*((hot*hot*hot+strip*0.83)*finish.z)+neon*(sweep*lighting.w);
    gl_FragColor = pixelAlpha * (finish.w>0.0 ? vec4(clamp(metal,0.0,1.0),1.0)*coverage
                                             : vec4(mix(bg,metal,coverage),1.0));
}
)glsl";

// The single material texture belongs to the GL context, never the component.
// JUCE releases associated objects on that context before destroying it. A
// component can therefore dock, float or move to another monitor/context.
struct LightTable final : juce::ReferenceCountedObject
{
    juce::OpenGLTexture texture;
    std::array<juce::PixelARGB, 2048> pixels {};
    bool failed = false;

    static LightTable& get (juce::OpenGLContext& context)
    {
        constexpr const char* key = "Y2K.LiquidChrome.studio";
        auto* table = static_cast<LightTable*> (context.getAssociatedObject (key));
        if (! table) context.setAssociatedObject (key, table = new LightTable());
        return *table;
    }

    void bind (const Material& mat)
    {
        bool update = texture.getTextureID() == 0;
        size_t i = 0;
        auto add = [&] (RGB colour)
        {
            const auto next = juceColour (colour).getPixelARGB();
            auto& prev = pixels[i++];
            update = update || prev.getNativeARGB() != next.getNativeARGB();
            prev = next;
        };
        for (auto c : mat.ramp) add (c);
        for (auto c : mat.film) add (c);
        if (update) texture.loadARGB (pixels.data(), (int)pixels.size(), 1);
        else texture.bind();
    }
};
}
