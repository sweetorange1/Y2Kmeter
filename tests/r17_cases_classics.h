// Included by r17_catalog.h in the room test's private namespace.
void Book::basic()
{
    group = String::fromUTF8 ("基础动作");
    const auto cycle = [&] (const char* id, const char* title, Activity what, int side)
    {
        start (id, title, false);
        for (const auto t : { .25f, .75f })
        {
            Cel c;
            c.actor.pose.activity = what;
            c.actor.pose.phase = t;
            c.actor.pose.facing = side;
            add (c);
        }
    };
    cycle ("idle", "原地眨眼", Activity::idle, 1);
    cycle ("walk-r", "向右散步", Activity::walk, 1);
    cycle ("walk-l", "向左散步", Activity::walk, -1);
    cycle ("run-r", "向右小跑", Activity::run, 1);
    cycle ("run-l", "向左小跑", Activity::run, -1);
    cycle ("rest", "坐下打盹", Activity::rest, 1);
    start ("release", "松手、摔落、起身");
    RoomInput in;
    in.bounds = { 0, 0, width, ground + 2 };
    Cel c;
    c.actor.dropAt ({home, 53});
    for (double dt : {0., .24, .40, .51, .62})
    {
        c.feet = c.actor.advance (in, dt);
        const auto a = c.actor.pose.activity;
        c.nativeDrop = a == Activity::fall || a == Activity::land;
        c.room = c.nativeDrop ? -1 : 5;
        add (c);
    }
    check (c.actor.pose.activity == Activity::idle && c.feet.y == ground, "R17 drop lands");
    start ("jump", "跃起、回落、站稳");
    for (const auto state : {Activity::idle, Activity::jump, Activity::fall, Activity::land, Activity::idle})
    {
        Cel pose;
        pose.actor.pose.activity = state;
        if (state == Activity::jump || state == Activity::fall)
            pose.feet.y -= state == Activity::jump ? 41 : 24;
        add (pose);
    }
    group = String::fromUTF8 ("换装");
    const char* costumes[] { "原色", "耳机", "王冠", "星星发夹", "蝴蝶结", "天线" };
    for (int outfit = 0; outfit < (int) std::size (costumes); ++outfit)
    {
        start ("outfit-" + String (outfit), costumes[outfit], false);
        for (int i = 0; i < 6; ++i)
        {
            Cel pose;
            pose.room = i == 0 ? 3 : 5;
            pose.outfit = outfit;
            pose.actor.pose.activity = i == 0 ? Activity::idle : i == 5 ? Activity::cheer : Activity::walk;
            pose.actor.pose.phase = i % 2 == 1 ? .25f : .75f;
            pose.actor.pose.facing = i > 2 ? -1 : 1;
            add (pose);
        }
    }
    group = String::fromUTF8 ("弹珠台");
    for (int bonus : {0, 1})
    {
        start (bonus ? "bonus" : "cheer", bonus ? "得分彩星" : "摇球加油", false);
        for (int i = 0; i < 2; ++i)
        {
            Cel mascot;
            mascot.room = 4;
            mascot.action = bonus;
            mascot.time = i + .25;
            add (mascot);
        }
    }
}

void Book::classics()
{
    RoomInput in;
    in.bounds = {0, 0, width, ground + 2};
    in.room = 0;
    in.hasAudio = true;
    in.brightness = 1.f;
    group = String::fromUTF8 ("语谱图");
    Cel star;
    star.room = 0;
    star.classic = true;
    star.feet = star.actor.advance (in, 0.);
    const char* catches[] { "右扑第一颗星", "反身收第二颗星", "第三颗星和星座" };
    for (int n = 0; n < 3; ++n)
    {
        start ("net-" + String (n + 1), catches[n]);
        in.spark = { n == 1 ? 61.f : n == 0 ? 118.f : 112.f, 76.f - 4.f * n };
        bool spotted = false;
        for (int j = 0; j < 125; ++j)
        {
            star.feet = star.actor.advance (in, .05);
            if (star.actor.hasStar()) { spotted = true; break; }
        }
        check (spotted && star.actor.pose.netSide == (n == 1 ? -1 : 1), "R17 nearby star direction");
        add (star);
        for (double dt : { .99, .99, 1., .29, .5, .49, .5, .53 })
        {
            star.feet = star.actor.advance (in, dt);
            add (star);
        }
        check (star.actor.catches() == n + 1, "R17 star collection advances");
        if (n == 2)
        {
            star.feet = star.actor.advance (in, .46);
            add (star);
        }
    }
    start ("hold", "冻结和解冻");
    in.spark = { 65.f, 70.f };
    for (int j = 0; j < 100 && ! star.actor.hasStar(); ++j) star.feet = star.actor.advance (in, .05);
    add (star);
    in.hold = true;
    star.feet = star.actor.advance (in, .25);
    check (star.actor.frozen, "R17 freeze");
    add (star);
    in.hold = false;
    star.feet = star.actor.advance (in, .1);
    star.action = 3;
    add (star);
    start ("stardust", "出门带走星光", false);
    for (int i = 0; i < 3; ++i)
    {
        Cel dust;
        dust.room = 1;
        dust.actor.pose.activity = Activity::walk;
        dust.actor.pose.phase = i == 1 ? .75f : .25f;
        dust.wet = i == 2 ? 0.f : 1.f;
        add (dust);
    }

    group = String::fromUTF8 ("VU 表");
    in.room = 1;
    in.hasAudio = false;
    in.needle = {80.f, 66.f};
    in.restingNeedle = in.needle;
    start ("needle", "指针 · 针尖平衡训练");
    Cel vu;
    vu.room = 1;
    vu.classic = true;
    vu.feet = vu.actor.advance (in, 0.);
    int jumpFrames = 0;
    for (int j = 1; j < 150; ++j)
    {
        vu.feet = vu.actor.advance (in, .05);
        if (vu.actor.pose.activity == Activity::balance) break;
        if (vu.actor.pose.activity == Activity::jump)
        {
            if (++jumpFrames == 6 || jumpFrames == 14) add (vu);
        }
        else if (j % 13 == 0) add (vu);
    }
    check (vu.actor.pose.activity == Activity::balance && jumpFrames > 0, "R17 VU hop");
    in.hasAudio = true;
    for (int k : {0, 1, 2, 3, 4, 2})
    {
        in.needleTravel = k * .25f;
        in.needle = { 50.f + k * 15.f, 62.f + 4.f * std::abs (k - 2) };
        vu.feet = vu.actor.advance (in, 1.);
        add (vu);
    }
    const char* gym[] { "条形表 · 灯带冲刺", "灯块 · 壶铃弯举", "灯阶 · 屈膝纵跳", "镜像 · 双侧拉力带", "极简表 · 节拍跳绳" };
    for (int style = 0; style < 5; ++style)
    {
        auto cue = cueFor (Play::traffic, 0, style);
        cue.value = (style & 1) ? .94f : .41f;
        cue.aim ({style == 4 ? 52.f : style & 1 ? 48.f : 110.f, style == 4 ? 67.f : 53.f});
        play ("traffic-" + String (style), gym[style], cue);
    }

    group = String::fromUTF8 ("音箱");
    in.room = 2;
    in.hasAudio = false;
    in.cones = { Point<float> (44, 84), Point<float> (116, 84) };
    in.coneCentres = { Point<float> (48, 49), Point<float> (112, 49) };
    Cel speaker;
    speaker.room = 2;
    speaker.classic = true;
    speaker.feet = speaker.actor.advance (in, 0.);
    start ("woofer", "静音时在喇叭间蹦跳");
    bool grounded = false;
    for (int j = 1; j < 210; ++j)
    {
        speaker.feet = speaker.actor.advance (in, .05);
        const bool onTop = speaker.actor.pose.activity == Activity::land;
        if (onTop && ! grounded) add (speaker);
        else if (! onTop && j % 10 == 0) add (speaker);
        grounded = onTop;
        if (speaker.actor.bounces() == 2) break;
    }
    check (speaker.actor.bounces() == 2, "R17 cone contacts");
    in.hasAudio = true;
    for (int strong : {0, 1})
    {
        start (strong ? "drums-heavy" : "drums-light", strong ? "重击和镲片光环" : "轻击和左右音符");
        in.energy.fill (strong ? .81f : .2f);
        Cel drums;
        drums.room = 2;
        drums.classic = true;
        drums.feet = drums.actor.advance (in, 0.);
        for (int k = 0; k < 100 && drums.actor.pose.activity != Activity::drum; ++k)
            drums.feet = drums.actor.advance (in, .05);
        for (int hit = 0; hit < 2; ++hit)
        {
            for (double dt : {.16, .31, .29})
            {
                drums.feet = drums.actor.advance (in, dt);
                add (drums);
            }
            check (drums.actor.pose.drum[hit] == 2 && drums.actor.pose.accent[hit] == (strong != 0),
                   "R17 alternating drum strokes");
            drums.feet = drums.actor.advance (in, .24);
        }
    }
}
