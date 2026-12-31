// One pass per gesture or visibly different instrument style. A tempo or
// amplitude change alone need not multiply the same drawing indefinitely.
void Book::instruments()
{
    constexpr std::array<unsigned char, 12> envelope { 2, 4, 6, 2, 3, 8, 6, 7, 5, 2, 4, 1 };
    group = String::fromUTF8 ("响度");
    const char* ladders[] { "瞬时响度爬梯", "短时响度爬梯", "综合响度爬梯", "真峰值左梯", "真峰值右梯", "均方根左梯", "均方根右梯" };
    for (int i = 0; i < 7; ++i)
    {
        auto c = cueFor (Play::lift, i + 1, 0, 5);
        const float x = (i == 3 || i == 5) ? 61.f : 99.f;
        c.aim ({ x, 53.f });
        c.detail = { x - 10.f, 53.f, 20.f, 60.f };
        play ("ladder-" + String (i), ladders[i], c);
    }
    auto low = cueFor (Play::lift, 1, 0, 3);
    low.detail = {};
    low.anchored = false;
    play ("ladder-empty", "蹲看暗灯", low);
    const char* labels[] { "瞬时登高成绩单", "短时登高成绩单", "综合登高成绩单", "真峰值冲顶过载", "均方根登高成绩单", "主题表侧身撕成绩单" };
    for (int i = 0; i < 6; ++i)
    {
        auto c = cueFor (Play::lift, 10 + i % 5, i == 5 ? 2 : 1, i == 3 ? 12 : -146 - i * 7);
        c.aim ({ i == 5 ? 60.f : 80.f, i == 4 ? 82.f : 28.f });
        c.pattern[0] = i == 3;
        c.pattern[1] = i == 4;
        c.pattern[2] = i == 5;
        c.detail = { c.anchor.x - 16, c.anchor.y - 2, 32.f, 4.f };
        play ("receipt-" + String (i), labels[i], c);
    }

    group = String::fromUTF8 ("示波器");
    auto rope = cueFor (Play::rope);
    rope.aim ({87.f, 76.f});
    play ("rope-r", "踏波向右走", rope);
    rope.aim ({73.f, 76.f});
    play ("rope-l", "踏波向左走", rope);
    play ("scatter", "散点捉萤火虫", cueFor (Play::rope, 0, 1, 0x00ff5894));
    auto lobe = cueFor (Play::rope, 0, 2, 0x005affd5);
    lobe.aim ({ 56.f, 39.f });
    play ("lissajous", "李萨如双瓣绕线", lobe);

    group = String::fromUTF8 ("编织示波器");
    const char* woven[] { "历史波形滚印", "历史条形打孔", "缝合分界线", "织出围巾",
                            "镜像滚印", "镜像打孔", "镜像缝线", "镜像打结" };
    for (int i = 0; i < 8; ++i)
    {
        const int zone = 1 + i % 4;
        auto c = cueFor (Play::scarf, zone, i < 4 ? 0 : 11, zone == 4 ? 3 : i == 6 ? 2 : 1);
        c.aim ({ (zone <= 2) == (i < 4) ? 54.f : 106.f, 45.f });
        for (size_t k = 0; k < envelope.size(); ++k)
            c.pattern[k] = (unsigned char) ((envelope[k] << 4) | envelope[11 - k]);
        play ("woven-" + String (i), woven[i], c);
    }

    group = String::fromUTF8 ("频谱");
    const char* peaks[] { "填充峰挖宝", "曲线峰挖宝", "分段柱矿脉取电", "辉光峰挖宝", "能量峰挖宝", "LED 柱矿脉充电", "镜像峰挖宝" };
    for (int i = 0; i < 7; ++i)
    {
        auto c = cueFor (Play::towers, 0, i);
        // Mirrored spectra expose their summits above the centre line.
        c.aim ({ i == 1 || i == 2 || i == 3 || i == 6 ? 66.f : 94.f, i == 6 ? 54.f : 76.f });
        play ("peak-" + String (i), peaks[i], c);
    }
    const char* rotated[] { "撑伞挡落矿", "挡住左飞碎晶", "挡住右飞碎晶" };
    for (int i = 1; i < 4; ++i)
    {
        auto c = cueFor (Play::towers, 0, 10 * i);
        c.aim ({ i == 1 ? 98.f : i == 2 ? 130.f : 30.f, i == 1 ? 27.f : 89.f });
        play ("wall-" + String (i), rotated[i - 1], c);
    }

    group = String::fromUTF8 ("3D 语谱图");
    const char* hills[] { "山脊刹雪", "雪山围巾蝴蝶结", "雪脊冲刺", "雪地放风筝", "雪夜提灯", "冰晶搭积木" };
    for (int i = 0; i < 6; ++i)
    {
        auto c = cueFor (Play::ski, 0, i, 12);
        c.pattern = envelope;
        c.aim ({ i == 0 || i == 2 ? 80.f : 101.f, 53.f });
        play ("mountain-" + String (i), hills[i], c);
    }

    group = String::fromUTF8 ("波形历史");
    const char* reels[] { "单轨收割机", "上轨收盒带", "下轨卷开盘带", "纵向收盒带", "纵向卷开盘带" };
    const int styles[] { 0, 4, 5, 14, 15 };
    for (int i = 0; i < 5; ++i)
    {
        auto c = cueFor (Play::cart, i ? 1 + (i - 1) % 2 : 0, styles[i]);
        c.pattern = envelope;
        c.aim ({ i > 2 ? 55.f : 82.f, i == 2 ? 67.f : 39.f });
        play ("harvest-" + String (i), reels[i], c);
    }

    group = String::fromUTF8 ("相位");
    const char* phaseNames[] { "镜像击掌", "重影追赶", "同相举绿旗", "反相举红旗", "宽度卷尺", "左右配平" };
    for (int i = 0; i < 6; ++i)
    {
        auto c = cueFor (Play::mirror, i < 2 ? 1 : i < 4 ? 2 : i - 1, i % 2);
        c.value = i == 1 || i == 3 ? .32f : .8f;
        if (i == 5) c.bias = -.5f;
        if (i & 1) c.aim ({ 57.f, 49.f });
        play ("phase-" + String (i), phaseNames[i], c);
    }

    group = String::fromUTF8 ("动态");
    const char* dynamics[] { "左峰值抡锤", "右峰值抡锤", "左 RMS 砝码测压", "右 RMS 砝码测压", "短时动态弹簧", "综合动态弹簧",
                             "峰均比弹簧", "历史曲线描图", "历史填充印迹", "低频大鼓", "中频军鼓", "高频镲片" };
    for (int z = 1; z <= 12; ++z)
    {
        auto c = cueFor (Play::spring, z, z % 2);
        c.pattern = envelope;
        c.aim ({ z == 2 || z == 4 || z == 6 ? 57.f : 103.f, 44.f });
        play ("dynamics-" + String (z), dynamics[z - 1], c);
    }

    group = String::fromUTF8 ("立体声场");
    const char* fishing[] { "中间抛竿", "左侧钓鱼", "右侧钓鱼", "收回空钩" };
    for (int i = 0; i < 4; ++i)
    {
        auto c = cueFor (Play::beam, i % 3, i % 3);
        c.aim ({ i == 1 ? 49.f : i == 2 ? 111.f : 80.f, 42.f });
        c.value = i == 1 ? .25f : .85f;
        c.anchored = i != 3;
        play ("fishing-" + String (i), fishing[i], c);
    }
    group = String::fromUTF8 ("立体声频段图");
    const char* leads[] { "曲线左路拔河", "填充右路拔河", "柱形夹取", "曲线修补", "填充区接线", "柱形区修补", "空频段收线" };
    for (int i = 0; i < 7; ++i)
    {
        auto c = cueFor (Play::cable, 1 + i % 2, i % 6);
        c.pattern[0] = (unsigned char) (i % 3);
        c.bias = i & 1 ? .54f : -.52f;
        c.aim ({ 55.f + 25.f * (i % 3), i & 1 ? 64.f : 35.f });
        c.anchored = i != 6;
        play ("cable-" + String (i), leads[i], c);
    }

    group = String::fromUTF8 ("扒谱");
    const char* notes[] { "脚踏琴键", "卷帘打孔纸带", "五度圈手摇柄", "校音偏高", "校音对准" };
    for (int i = 0; i < 5; ++i)
    {
        auto c = cueFor (Play::keys, std::min (4, i + 1), 0, 63 + i);
        c.pattern = envelope;
        if (i == 2) c.pattern[0] = 7;
        if (i >= 3) { c.bias = i == 3 ? .63f : 0.f; c.pattern[0] = 1; }
        c.aim ({ i == 0 || i == 2 ? 50.f : 107.f, 34.f });
        play ("score-" + String (i), notes[i], c);
    }
}
