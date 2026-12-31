void Book::devices()
{
    group = String::fromUTF8 ("速度与调性");
    const char* rhythm[] { "摆锤跟拍", "大调编钟", "小调编钟", "调性待定" };
    for (int i = 0; i < 4; ++i)
    {
        auto c = cueFor (Play::metronome, i ? 2 : 1, i == 2 ? 2 : 0, 108);
        c.pattern[0] = (unsigned char) (i == 3 ? 0 : 5);
        c.pattern[1] = i == 2;
        if (! i) c.aim ({ 56.f, 29.f });
        play ("tempo-" + String (i), rhythm[i], c);
    }

    group = String::fromUTF8 ("录音机");
    const char* recorder[] { "待机绕带", "待机打板", "历史波形记录", "数字计时", "卡带走带", "双针摆动", "收进红色引带" };
    for (int i = 0; i < 7; ++i)
    {
        auto c = cueFor (Play::record, i < 2 ? 1 + i : i == 6 ? 12 : 11, i < 2 || i == 6 ? 2 : i - 2, i < 2 ? 0 : 24);
        c.pattern[0] = i < 2;
        c.bias = .57f;
        if (i == 1 || i == 6) c.aim ({ 51.f, 67.f });
        play ("recorder-" + String (i), recorder[i], c);
    }

    group = String::fromUTF8 ("电脑状态");
    const char* monitor[] { "CPU 强风", "CPU 融冰", "GPU 双风扇", "GPU 冰敷", "内存搬运", "显存搬运",
                            "读写磁盘", "下载收包", "上传送包", "电池充电", "探测断线", "CPU 微风", "GPU 微风", "电池放电" };
    for (int i = 0; i < 14; ++i)
    {
        const int part = i <= 10 ? i : i == 11 ? 0 : i == 12 ? 2 : 9;
        auto c = cueFor (Play::fan, 1 + std::min (9,part), i % 4, part);
        c.value = i == 10 ? 0.f : i == 11 || i == 12 ? .14f : .85f;
        c.bias = i == 9 ? 1.f : 0.f;
        c.aim ({ i % 2 ? 67.f : 93.f, 32.f });
        play ("sensor-" + String (i), monitor[i], c);
    }

    group = String::fromUTF8 ("小工具");
    const char* tools[] { "计算器加法牌", "HEX 取色滴管", "秒表冲线", "倒计时闹铃", "换算尺", "翻页钟", "便签折纸", "布谷鸟报时",
                          "RGB 取色滴管", "HSL 取色滴管" };
    for (int i = 0; i < (int) std::size (tools); ++i)
    {
        const int tool = i == 7 ? 5 : i > 7 ? 1 : i;
        auto c = cueFor (Play::gadget, i % 2 + 1, tool, tool);
        c.pattern[0] = c.zone == 1;
        c.pattern[1] = (unsigned char) (i > 7 ? i - 7 : i == 7);
        c.aim ({ c.zone == 1 ? 54.f : 106.f, 43.f });
        play ("tool-" + String (i), tools[i], c);
    }

    group = "Winamp";
    const char* deck[] { "停播插头", "播放接线", "暂停休息", "前级推子", "频段推子", "递送歌票", "空列表", "封面相片", "折叠主机" };
    const int deckId[] { 1, 1, 1, 2, 2, 3, 3, 4, 1 };
    for (int i = 0; i < 9; ++i)
    {
        const int status = i == 0 || i == 6 ? 0 : i == 2 ? 2 : 1;
        auto c = cueFor (Play::tape, deckId[i], i == 8 ? 1 : 0, status);
        c.pattern[0] = (unsigned char) (status == 1 ? 0 : status == 2 ? 1 : 2);
        c.pattern[1] = i == 8;
        c.pattern[2] = (unsigned char) (i == 4 ? 6 : i == 5 ? 3 : 0);
        if (deckId[i] == 3) c.bias = i == 6 ? -1.f : 1.f;
        c.value = i == 6 ? 0.f : i == 3 ? .29f : .76f;
        c.aim ({ i == 3 || i == 5 ? 64.f : 114.f, 40.f });
        play ("amp-" + String (i), deck[i], c);
    }

    group = String::fromUTF8 ("歌曲铭牌");
    const char* card[] { "方封取唱片", "黑胶搓碟", "迷你光碟", "CRT 唱片", "拍立得封套", "透明卡带", "歌名麦克风", "艺人快照",
                         "节拍律动", "调性弹奏", "紧凑歌名" };
    for (int i = 0; i < 11; ++i)
    {
        auto c = cueFor (Play::stamp, i < 6 ? 1 : i == 10 ? 2 : i - 4, i < 6 ? i : i == 10 ? 6 : 1, 137 + i);
        c.aim ({ i < 6 || i == 10 ? 52.f : 106.f, i == 10 ? 60.f : 46.f });
        c.detail = i == 10 ? juce::Rectangle<float> (35.f, 48.f, 34.f, 12.f)
                           : juce::Rectangle<float> (c.anchor.x - 20.f, 24.f, 40.f, 22.f);
        c.pattern[0] = (unsigned char) (i == 8 ? 124 : i == 9 ? 4 : 0);
        c.pattern[1] = i == 9;
        play ("card-" + String (i), card[i], c);
    }

    group = String::fromUTF8 ("极坐标声环");
    const char* shows[] { "卫星绕行", "声呐飞碟", "组装环形线框", "双弦拨奏", "五瓣玫瑰", "十二边隧道", "星云磁铁", "八折万花筒",
                          "组装方形线框", "组装三角线框", "三瓣玫瑰", "七瓣玫瑰", "六边隧道", "八边隧道", "六折万花筒", "十二折万花筒" };
    constexpr int stageMode[] { 0, 1, 2, 3, 4, 5, 6, 7, 2, 2, 4, 4, 5, 5, 7, 7 };
    constexpr int symmetry[]  { 0, 1, 2, 0, 1, 2, 0, 1, 0, 0, 0, 2, 0, 1, 0, 2 };
    static_assert (std::size (shows) == std::size (stageMode) && std::size (stageMode) == std::size (symmetry));
    for (int i = 0; i < (int) std::size (shows); ++i)
    {
        auto c = cueFor (Play::orbit, i % 4 + 1, stageMode[i], stageMode[i]);
        c.aim ({ i % 2 == 0 ? 63.f : 97.f, 40.f });
        c.pattern[0] = (unsigned char) symmetry[i];
        c.pattern[1] = (unsigned char) (i == 9 ? 3 : (i % 4));
        play ("stage-" + String (i), shows[i], c);
    }

    group = String::fromUTF8 ("液态铬");
    play ("chrome", "沾住、吞没、挣脱", cueFor (Play::chrome));
    group = "MilkDrop";
    const char* twins[] { "手动换景分身", "自动定时", "节拍分身", "落拍分身", "底鼓分身", "换歌分身" };
    for (int i = 0; i < 6; ++i)
    {
        auto c = cueFor (Play::prism, 1 + i % 2, i, 14 + i);
        c.aim ({ i % 2 ? 94.f : 66.f, 43.f });
        play ("prism-" + String (i), twins[i], c);
    }
}
