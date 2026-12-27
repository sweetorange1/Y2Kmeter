// Software-only paths include chroma-key windows, native snapshots and
// exporters. Share a small, lazily started pool across all panels. The paint
// caller also consumes tiles; a queued job can be withdrawn once it has done
// all the work. No worker touches JUCE graphics or outlives the locked bitmap.
struct ChromePool
{
    juce::ThreadPool threads { 3 };
};

struct RasterRows
{
    struct Lane
    {
        std::vector<Accum> accum, belt;
        std::vector<uint32_t> first, second;
    };
    std::array<Lane, 4> lanes;
    std::unique_ptr<juce::SharedResourcePointer<ChromePool>> pool;

    static bool canSplit (int w, int h) noexcept
    {
        return w*h >= 225000 && juce::SystemStats::getNumCpus() >= 6;
    }

    template<class Draw>
    void run (int w, int h, Draw draw)
    {
        if (! canSplit (w,h))
        {
            draw (lanes.front(),0,h);
            return;
        }
        if (! pool) pool = std::make_unique<juce::SharedResourcePointer<ChromePool>>();
        auto& threads = (**pool).threads;
        std::atomic<int> next { 0 };
        auto render = [&] (Lane& lane)
        {
            for (;;)
            {
                const int row = next.fetch_add (16,std::memory_order_relaxed);
                if (row >= h) return;
                draw (lane,row,std::min (row+16,h));
            }
        };
        struct Worker final : juce::ThreadPoolJob
        {
            decltype(render)& fn;
            Lane& data;
            Worker (decltype(render)& f, Lane& d) : ThreadPoolJob ("Chrome"), fn(f), data(d) {}
            JobStatus runJob() override { fn (data); return jobHasFinished; }
        };
        Worker a (render,lanes[1]), b (render,lanes[2]), c (render,lanes[3]);
        for (auto* job : { &a,&b,&c }) threads.addJob (job,false);
        render (lanes.front());
        for (auto* job : { &a,&b,&c }) threads.removeJob (job,false,-1);
    }

    // JUCE software affine resampling visits four source pixels for every
    // destination pixel. Scale separably, reusing a filtered line as we move
    // down the image, then present the cached result at a 1:1 pixel ratio.
    struct Tap { int lo, hi; uint32_t weight; };
    static Tap tap (int at, int dst, int src) noexcept
    {
        const auto x = std::clamp ((at+.5f)*src/dst-.5f,0.f,(float)(src-1));
        return { (int)x, std::min (src-1,(int)x+1), (uint32_t)((x-(int)x)*256+.5f) };
    }
    static uint32_t mix (uint32_t a, uint32_t b, uint32_t t) noexcept
    {
        constexpr uint32_t pairs = 0x00ff00ff;
        const auto rb = ((a & pairs)*(256-t)+(b & pairs)*t+0x00800080) >> 8;
        const auto ag = ((a>>8 & pairs)*(256-t)+(b>>8 & pairs)*t+0x00800080);
        return (rb & pairs) | (ag & ~pairs);
    }
    juce::Image scaled;
    std::vector<Tap> columns;
    void scale (const juce::Image& input, int w, int h, bool changed, bool transparent)
    {
        // Opaque backgrounds can use JUCE's plain RGB blit instead of
        // blending millions of fully opaque pixels on every repaint.
        const auto format = transparent ? juce::Image::ARGB : juce::Image::RGB;
        if (scaled.getWidth() != w || scaled.getHeight() != h || scaled.getFormat() != format)
            scaled = juce::Image (format,w,h,false,juce::SoftwareImageType());
        else if (! changed) return;
        if (! scaled.isValid()) return;

        juce::Image::BitmapData source (input,juce::Image::BitmapData::readOnly);
        juce::Image::BitmapData dest (scaled,juce::Image::BitmapData::writeOnly);
        columns.resize ((size_t)w);
        for (int x=0; x<w; ++x) columns[(size_t)x] = tap (x,w,source.width);
        for (auto& lane : lanes)
        {
            lane.first.resize ((size_t)w);
            lane.second.resize ((size_t)w);
        }
        run (w,h,[&] (Lane& lane, int begin, int end)
        {
            auto load = [&] (std::vector<uint32_t>& row, int y)
            {
                const auto* src = reinterpret_cast<const juce::PixelARGB*> (source.getLinePointer (y));
                for (int x=0; x<w; ++x)
                {
                    const auto p = columns[(size_t)x];
                    row[(size_t)x] = mix (src[p.lo].getNativeARGB(),src[p.hi].getNativeARGB(),p.weight);
                }
            };
            int prev = -1;
            for (int y=begin; y<end; ++y)
            {
                const auto p = tap (y,h,source.height);
                if (prev != p.lo)
                {
                    if (prev >= 0 && p.lo == prev+1) lane.first.swap (lane.second);
                    else load (lane.first,p.lo);
                    load (lane.second,p.hi);
                    prev = p.lo;
                }
                auto* dst = dest.getLinePointer (y);
                for (int x=0; x<w; ++x)
                {
                    const auto pixel = mix (lane.first[(size_t)x],lane.second[(size_t)x],p.weight);
                    if (transparent) std::memcpy (dst+4*x,&pixel,4);
                    else reinterpret_cast<juce::PixelRGB*> (dst)[x].setARGB (
                        255,(juce::uint8)(pixel>>16),(juce::uint8)(pixel>>8),(juce::uint8)pixel);
                }
            }
        });
    }
};
