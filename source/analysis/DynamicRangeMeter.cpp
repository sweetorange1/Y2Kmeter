#include "source/analysis/AnalyserHub.h"
#include <cmath>
#include <algorithm>
#include <vector>

// ==========================================================
// DynamicRangeMeter —— 实时动态范围检测
// ==========================================================

void DynamicRangeMeter::prepare(double sr)
{
    const double safeSr = (std::isfinite (sr) && sr >= 10.0) ? juce::jmin (sr, 768000.0) : 44100.0;
    sampleRate = safeSr;
    blockSize  = juce::jmax (1, (int) std::round (sampleRate * 0.1)); // 100ms
    reset();
}

void DynamicRangeMeter::reset()
{
    blockCounter = 0;
    blockPeakL = blockPeakR = 0.0f;
    blockSumSqL = blockSumSqR = 0.0;

    shortPeakDb.fill (-144.0f);
    shortRmsDb.fill (-144.0f);
    shortCount = 0;
    shortWrite = 0;

    allPeakHist.fill(0);
    allRmsHist .fill(0);

    silenceSamples = 0.0;

    lastPeakL = lastPeakR = -144.0f;
    lastRmsL  = lastRmsR  = -144.0f;

    const juce::SpinLock::ScopedLockType sl(snapLock);
    snap = Snapshot{};
}

float DynamicRangeMeter::percentileTop20(const std::array<float, shortBlockCount>& v, int count) noexcept
{
    const int cap = juce::jlimit (0, shortBlockCount, count);
    if (cap <= 0)
        return -144.0f;

    // 栈上定长拷贝 + std::isfinite 过滤（防止 NaN 破坏 std::sort 严格弱序 UB）
    std::array<float, shortBlockCount> tmp {};
    int N = 0;
    for (int i = 0; i < cap; ++i)
    {
        const float val = v[(size_t) i];
        if (std::isfinite (val))
            tmp[(size_t) N++] = val;
    }
    if (N <= 0)
        return -144.0f;

    std::sort (tmp.begin(), tmp.begin() + N);  // 升序

    // top 20% 对应下标 [ceil(0.8*N) , N)，取其均值
    const int start = juce::jlimit(0, N - 1, (int) std::ceil(0.8 * N) - 1);
    double sum = 0.0;
    int cnt = 0;
    for (int i = start; i < N; ++i) { sum += tmp[(size_t) i]; ++cnt; }
    return (cnt > 0) ? (float)(sum / cnt) : -144.0f;
}

void DynamicRangeMeter::addToHist (std::array<int, drHistBins>& h, float db) noexcept
{
    if (! std::isfinite (db))
        db = drHistMinDb;

    const int idx = juce::jlimit (0, drHistBins - 1,
                                  (int) std::lround ((db - drHistMinDb) / drHistBinDb));
    ++h[(size_t) idx];
}

float DynamicRangeMeter::percentileTop20FromHist (const std::array<int, drHistBins>& h) noexcept
{
    long long total = 0;
    for (int c : h) total += c;
    if (total <= 0) return -144.0f;

    // 上尾 20% 的样本数（至少 1 个）
    float need = juce::jmax (1.0f, (float) total * 0.2f);

    double sum = 0.0;
    float taken = 0.0f;
    for (int i = drHistBins - 1; i >= 0 && need > 0.0f; --i)
    {
        const int c = h[(size_t) i];
        if (c <= 0) continue;

        const float binDb = drHistMinDb + (float) i * drHistBinDb;
        const float take  = juce::jmin ((float) c, need);   // 边界箱按比例计入
        sum  += (double) binDb * (double) take;
        taken += take;
        need  -= take;
    }

    return (taken > 0.0f) ? (float) (sum / (double) taken) : -144.0f;
}

void DynamicRangeMeter::finishBlock()
{
    if (blockCounter <= 0) return;

    const float peakL = std::isfinite (blockPeakL) ? blockPeakL : 0.0f;
    const float peakR = std::isfinite (blockPeakR) ? blockPeakR : 0.0f;
    const double meanSqL = std::isfinite (blockSumSqL) && blockSumSqL >= 0.0
                               ? (blockSumSqL / (double) blockCounter) : 0.0;
    const double meanSqR = std::isfinite (blockSumSqR) && blockSumSqR >= 0.0
                               ? (blockSumSqR / (double) blockCounter) : 0.0;
    const float rmsL  = (float) std::sqrt (meanSqL);
    const float rmsR  = (float) std::sqrt (meanSqR);

    // 转 dB
    auto toDb = [](float lin) -> float
    {
        if (! std::isfinite (lin) || lin < 1.0e-7f)
            return -144.0f;
        const float db = juce::Decibels::gainToDecibels (lin);
        return std::isfinite (db) ? db : -144.0f;
    };

    const float peakDb   = toDb(juce::jmax(peakL, peakR));
    // 能量平均：sqrt((rmsL² + rmsR²)/2)
    const float rmsMixed = (float) std::sqrt (0.5 * (meanSqL + meanSqR));
    const float rmsDb    = toDb(rmsMixed);

    // 写入短时定长环形队列（零堆分配）
    shortPeakDb[(size_t) shortWrite] = peakDb;
    shortRmsDb [(size_t) shortWrite] = rmsDb;
    shortWrite = (shortWrite + 1) % shortBlockCount;
    if (shortCount < shortBlockCount)
        ++shortCount;

    // 写入全程直方图（供 integratedDR 分位数计算，恒定内存、零分配）
    addToHist (allPeakHist, peakDb);
    addToHist (allRmsHist,  rmsDb);

    // 计算快照
    Snapshot ns;
    ns.peakL = toDb(peakL);
    ns.peakR = toDb(peakR);
    ns.rmsL  = toDb(rmsL);
    ns.rmsR  = toDb(rmsR);
    const float rawCrest = peakDb - rmsDb;
    ns.crest = std::isfinite (rawCrest) ? juce::jlimit (0.0f, 60.0f, rawCrest) : 0.0f;

    // shortDR
    const float sPeakTop = percentileTop20 (shortPeakDb, shortCount);
    const float sRmsTop  = percentileTop20 (shortRmsDb,  shortCount);
    const float rawShortDr = sPeakTop - sRmsTop;
    ns.shortDR = std::isfinite (rawShortDr) ? juce::jlimit (0.0f, 60.0f, rawShortDr) : 0.0f;

    // integratedDR：与 shortDR 一致的分位数法，窗口为全程（直方图统计）
    const float iPeakTop = percentileTop20FromHist (allPeakHist);
    const float iRmsTop  = percentileTop20FromHist (allRmsHist);
    const float rawIntDr = iPeakTop - iRmsTop;
    ns.integratedDR = std::isfinite (rawIntDr) ? juce::jlimit (0.0f, 60.0f, rawIntDr) : 0.0f;

    // 记录最后一次原始值
    lastPeakL = ns.peakL;
    lastPeakR = ns.peakR;
    lastRmsL  = ns.rmsL;
    lastRmsR  = ns.rmsR;

    {
        const juce::SpinLock::ScopedLockType sl(snapLock);
        snap = ns;
    }

    // ---- Integrated DR 静音自动重置 ----
    //   用本块（尚未清零）的合成 RMS 均方判断“无信号”：连续 silenceResetSeconds
    //   秒低于 -60 dBFS 门限时清空 integrated 累积，下次有信号重新累积。
    {
        const double blockMeanSq =
            (blockSumSqL + blockSumSqR) / (2.0 * static_cast<double>(blockCounter));
        if (blockMeanSq < silenceMeanSqThreshold)
        {
            silenceSamples += static_cast<double>(blockCounter);
            if (silenceSamples >= sampleRate * silenceResetSeconds)
            {
                allPeakHist.fill(0);
                allRmsHist .fill(0);
                silenceSamples = 0.0;
            }
        }
        else
        {
            silenceSamples = 0.0;
        }
    }

    // 块状态清空
    blockCounter = 0;
    blockPeakL = blockPeakR = 0.0f;
    blockSumSqL = blockSumSqR = 0.0;
}

void DynamicRangeMeter::pushStereo(const float* left, const float* right, int numSamples)
{
    pushStereoImpl (left, right, numSamples, false);
}

void DynamicRangeMeter::pushStereoImpl(const float* left, const float* right, int numSamples, bool knownClean)
{
    if (left == nullptr || right == nullptr || numSamples <= 0 || blockSize <= 0)
        return;

    int pos = 0;
    while (pos < numSamples)
    {
        const int rem   = numSamples - pos;
        const int need  = juce::jmax (1, blockSize - blockCounter);
        const int chunk = juce::jmin (rem, need);

        float  pkL  = blockPeakL;
        float  pkR  = blockPeakR;
        double sumL = blockSumSqL;
        double sumR = blockSumSqR;
        const float* pL = left  + pos;
        const float* pR = right + pos;

        for (int k = 0; k < chunk; ++k)
        {
            const float rawL = pL[k];
            const float rawR = pR[k];
            const float L = y2k::analysis::detail::meterInput (rawL, knownClean);
            const float R = y2k::analysis::detail::meterInput (rawR, knownClean);
            const float absL = std::abs (L);
            const float absR = std::abs (R);

            if (absL > pkL) pkL = absL;
            if (absR > pkR) pkR = absR;
            sumL += (double) L * (double) L;
            sumR += (double) R * (double) R;
        }

        blockPeakL   = pkL;
        blockPeakR   = pkR;
        blockSumSqL  = sumL;
        blockSumSqR  = sumR;
        blockCounter += chunk;
        pos          += chunk;

        if (blockCounter >= blockSize)
            finishBlock();
    }
}

DynamicRangeMeter::Snapshot DynamicRangeMeter::getSnapshot() const
{
    const juce::SpinLock::ScopedLockType sl(snapLock);
    return snap;
}
