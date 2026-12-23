/* Turns the rendered songs into music.bin: stereo AICA ADPCM with a loop that joins exactly.
 *   pack out.bin gain song0.raw loop0a loop0b song1.raw ...   (loop times in seconds)
 * File: "CSM1", count, then per song {offset, bytes, loop_byte, rate}; data in 8-byte frames,
 * 4 bytes (8 samples) of left then 4 of right, low nibble first. */
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include <math.h>
#include <vector>
#include <algorithm>
typedef std::vector<float> Sig;
struct St { int pred = 0, step = 127; bool operator==(const St& o) const { return pred == o.pred && step == o.step; } };
static const int k_scale[16] = {1, 3, 5, 7, 9, 11, 13, 15, -1, -3, -5, -7, -9, -11, -13, -15};
static const int k_adj[8] = {230, 230, 230, 230, 307, 409, 512, 614};
static void dec(St& s, int n) {
    s.pred = std::clamp(s.pred + s.step * k_scale[n] / 8, -32768, 32767);
    s.step = std::clamp((s.step * k_adj[n & 7]) >> 8, 127, 24576);
}
static int enc(St& s, int x) {
    int d = x - s.pred, n = std::min(7, (abs(d) << 2) / s.step);
    if (d < 0) n |= 8;
    dec(s, n);
    return n;
}
/* Treble: the AICA interpolates linearly from 22050 to 44100 Hz, which costs 1.5 dB at 5 kHz, 3.4 dB at
 * 7.5 kHz and 6.3 dB at 10 kHz. This FIR undoes that and adds a gentle 1.5 dB above 3 kHz. */
static const int TAPS = 63;
static std::vector<float> treble() {
    std::vector<float> h(TAPS); const int N = 512, C = TAPS / 2; const double pi = 3.14159265358979;
    for (int t = 0; t < TAPS; t++) {
        double a = 0;
        for (int k = 0; k <= N; k++) {
            const double f = 11025.0 * k / N, x = pi * f / 22050.0, sinc = x > 0 ? sin(x) / x : 1.0;
            const double shelf = pow(10.0, 1.5 / 20.0 * std::clamp((f - 2000.0) / 2000.0, 0.0, 1.0));
            const double g = std::min(1.0 / (sinc * sinc), 2.05) * shelf;
            a += g * cos(pi * k / N * (t - C)) * (k == 0 || k == N ? 0.5 : 1.0);
        }
        h[t] = a / N * (0.54 + 0.46 * cos(pi * (t - C) / (C + 1.0)));
    }
    return h;
}
/* Gain, treble and a look-ahead limiter with a finite window, so that both passes of the loop stay
 * the same. The ceiling leaves room for the effects in the AICA mix. */
static std::vector<float> master(const std::vector<int16_t>& raw, float gain, double& worst, double& busy) {
    const long n = raw.size() / 2; std::vector<float> y(n * 2), need(n), lo(n); static const std::vector<float> h = treble();
    for (int c = 0; c < 2; c++) for (long i = 0; i < n; i++) {
        float a = 0; for (int t = 0; t < TAPS; t++) { long k = i + t - TAPS / 2; if (k >= 0 && k < n) a += h[t] * raw[k * 2 + c]; }
        y[i * 2 + c] = a * gain;
    }
    const float CEIL = 29000.f; const long W = 660;   /* 30 ms to each side */
    for (long i = 0; i < n; i++) need[i] = std::min(1.f, CEIL / std::max(1.f, std::max(fabsf(y[i * 2]), fabsf(y[i * 2 + 1]))));
    std::vector<long> q(n); long qh = 0, qt = 0;      /* sliding minimum */
    for (long i = 0, r = 0; i < n; i++) {
        for (; r < n && r <= i + W; r++) { while (qt > qh && need[q[qt - 1]] >= need[r]) qt--; q[qt++] = r; }
        while (q[qh] < i - W) qh++;
        lo[i] = need[q[qh]];
    }
    std::vector<double> w(2 * W + 1); double sum = 0; for (long k = 0; k <= 2 * W; k++) sum += w[k] = 0.5 - 0.5 * cos(2 * 3.14159265358979 * (k + 1) / (2 * W + 2));
    worst = 1; busy = 0;
    for (long i = 0; i < n; i++) {
        double g = 1;
        if (lo[i] < 1.f || lo[std::max(0L, i - W)] < 1.f || lo[std::min(n - 1, i + W)] < 1.f) {
            g = 0; for (long k = 0; k <= 2 * W; k++) g += w[k] * lo[std::clamp(i + k - W, 0L, n - 1)];
            g /= sum;
        }
        if (g < worst) worst = g; if (g < 0.89) busy++;
        y[i * 2] *= g; y[i * 2 + 1] *= g;
    }
    busy *= 100.0 / n; return y;
}
int main(int argc, char** argv) {
    const int n = (argc - 3) / 3; const float gain = atof(argv[2]);
    std::vector<uint8_t> data; std::vector<uint32_t> hdr = {0x314D5343u, (uint32_t)n};
    for (int s = 0; s < n; s++) {
        FILE* f = fopen(argv[3 + s * 3], "rb"); if (!f) return 1;
        fseek(f, 0, SEEK_END); size_t len = ftell(f) / 4; rewind(f);
        std::vector<int16_t> raw(len * 2); if (fread(raw.data(), 4, len, f) != len) return 1; fclose(f);
        const long t1 = lround(atof(argv[4 + s * 3]) * 22050), p0 = lround(atof(argv[5 + s * 3]) * 22050) - t1;
        /* exact loop length: best match between the first and second time through */
        const long W = 22050 * 4, A = 22050 * 2;   /* around the loop point */ long P = 0; double best = -2;
        for (long p = p0 - 1200; p <= p0 + 1200; p++) {
            double xy = 0, xx = 0, yy = 0;
            for (long i = 0; i < W; i += 1) { double x = raw[(A + i) * 2], y = raw[(A + p + i) * 2]; xy += x * y; xx += x * x; yy += y * y; }
            double c = xy / sqrt(xx * yy + 1); if (c > best) { best = c; P = p; }
        }
        /* how alike both passes are, second by second after the start: the first ones differ by the tail */
        printf("song %d: loop %ld samples (%.3f s, mod 8 = %ld) match %.5f | start vs 2nd pass:", s, P, P / 22050.0, P % 8, best);
        for (int k = 0; k < 10; k++) {
            double e = 0, r = 1; for (long i = k * 22050L; i < (k + 1) * 22050L; i++) { double d = raw[i * 2] - raw[(i + P) * 2]; e += d * d; r += (double)raw[i * 2] * raw[i * 2]; }
            printf(" %.2f", sqrt(e / r));
        }
        printf("\n");
        const long Pq = (P + 4) / 8 * 8, L = 22050 / 8 * 8 * 4L;
        const long total = L + Pq, extra = std::min<long>(22050 * 20 / 8 * 8, Pq - 8);
        double worst, busy; const std::vector<float> snd = master(raw, gain, worst, busy);
        auto src = [&](int c, long i) -> int {
            float v;
            if (i < total) {
                v = snd[i * 2 + c];
                const long X = 512;   /* tiny crossfade into the loop point */
                if (i >= total - X) { float t = (i - (total - X)) / (float)X; v = v * (1 - t) + snd[(i - Pq) * 2 + c] * t; }
            } else v = snd[(i - Pq) * 2 + c];
            return (int)lrintf(v);
        };
        std::vector<uint8_t> nib[2]; std::vector<St> st[2]; double err = 0, sig = 1;
        for (int c = 0; c < 2; c++) {
            St q; nib[c].resize(total + extra); st[c].resize(total + extra + 1); st[c][0] = q;
            for (long i = 0; i < total + extra; i++) {
                int x = src(c, i); nib[c][i] = enc(q, x); st[c][i + 1] = q;
                if (i < total) { err += (double)(x - q.pred) * (x - q.pred); sig += (double)x * x; }
            }
        }
        /* loop where both decoders are in the same state as one loop earlier */
        long at = -1, bestat = 0; double bd = 1e18;
        for (long k = 0; k < extra; k += 8) {
            double d = 0; for (int c = 0; c < 2; c++) { const St &a = st[c][total + k], &b = st[c][L + k]; d += abs(a.pred - b.pred) + abs(a.step - b.step); }
            if (d < bd) { bd = d; bestat = k; } if (d == 0) { at = k; break; }
        }
        const long k = at >= 0 ? at : bestat, end = total + k, ls = L + k;
        while (data.size() % 2048) data.push_back(0);
        const uint32_t off = data.size();
        for (long i = 0; i < end; i += 8) for (int c = 0; c < 2; c++) for (int j = 0; j < 8; j += 2) data.push_back(nib[c][i + j] | nib[c][i + j + 1] << 4);
        hdr.insert(hdr.end(), {off, (uint32_t)end, (uint32_t)ls, 22050u});
        printf("   snr %.1f dB, limiter max %.1f dB, over 1 dB %.1f%% of the time, join after %ld samples, state diff %.0f, %.2f MB\n", 10 * log10(sig / err), -20 * log10(worst), busy, k, bd, end / 1048576.0);
        if (argc > 0) {   /* decode start -> end -> loop for listening tests */
            char nm[64]; sprintf(nm, "chk%d.raw", s); f = fopen(nm, "wb"); St q[2]; long p = 0;
            for (long o = 0; o < end + 22050 * 10; o++) { int16_t v[2]; for (int c = 0; c < 2; c++) { dec(q[c], nib[c][p]); v[c] = q[c].pred; } fwrite(v, 2, 2, f); if (++p == end) p = ls; }
            fclose(f);
        }
    }
    FILE* f = fopen(argv[1], "wb"); hdr.resize(512); hdr[511] = lround(gain * 1000);
    for (int s = 0; s < n; s++) hdr[2 + s * 4] += 2048;
    fwrite(hdr.data(), 4, 512, f); fwrite(data.data(), 1, data.size(), f); fclose(f);
    printf("%.2f MB\n", (data.size() + 2048) / 1048576.0);
}
