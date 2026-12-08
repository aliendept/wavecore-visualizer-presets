#include <OpenGL/OpenGL.h>
#include <OpenGL/gl3.h>
#include <projectM-4/projectM.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iostream>
#include <iterator>
#include <string>
#include <cstdlib>
#include <vector>

// These functions are part of libwebp's stable public C API.
extern "C" {
size_t WebPEncodeRGB(const uint8_t*, int, int, int, float, uint8_t**);
void WebPFree(void*);
int WebPGetInfo(const uint8_t*, size_t, int*, int*);
uint8_t* WebPDecodeRGBInto(const uint8_t*, size_t, uint8_t*, size_t, int);
}

namespace {
constexpr int width = 1200;
constexpr int height = 1500;
constexpr int cardWidth = width / 2;
constexpr int cardHeight = height / 2;
constexpr int framesPerSecond = 60;
constexpr int sampleRate = 44100;
constexpr int samplesPerFrame = sampleRate / framesPerSecond;
constexpr int totalFrames = 8 * framesPerSecond;
constexpr double tau = 6.28318530717958647692;

enum ExitCode { ok = 0, loadFailed = 10, black = 11, white = 12, uniform = 13, fatal = 70 };

class OffscreenContext {
public:
    bool initialize()
    {
        const CGLPixelFormatAttribute attributes[] = {
            kCGLPFAOpenGLProfile, static_cast<CGLPixelFormatAttribute>(kCGLOGLPVersion_3_2_Core),
            kCGLPFAAccelerated, kCGLPFAAllowOfflineRenderers, kCGLPFAColorSize,
            static_cast<CGLPixelFormatAttribute>(24), static_cast<CGLPixelFormatAttribute>(0)
        };
        CGLPixelFormatObj format = nullptr;
        GLint count = 0;
        CGLError error = CGLChoosePixelFormat(attributes, &format, &count);
        if (error == kCGLNoError && format) {
            error = CGLCreateContext(format, nullptr, &context);
            CGLDestroyPixelFormat(format);
        }
        if (!context || error != kCGLNoError || CGLSetCurrentContext(context) != kCGLNoError) {
            std::fprintf(stderr, "Could not create a CGL core context (%d)\n", error);
            return false;
        }

        glGenRenderbuffers(1, &color);
        glBindRenderbuffer(GL_RENDERBUFFER, color);
        glRenderbufferStorage(GL_RENDERBUFFER, GL_RGBA8, width, height);
        glGenFramebuffers(1, &framebuffer);
        glBindFramebuffer(GL_FRAMEBUFFER, framebuffer);
        glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, color);
        const GLenum status = glCheckFramebufferStatus(GL_FRAMEBUFFER);
        if (status != GL_FRAMEBUFFER_COMPLETE) {
            std::fprintf(stderr, "Preview framebuffer incomplete (0x%x)\n", status);
            return false;
        }
        glClearColor(0, 0, 0, 1);
        glClear(GL_COLOR_BUFFER_BIT);
        return true;
    }

    ~OffscreenContext()
    {
        if (context) {
            glDeleteFramebuffers(1, &framebuffer);
            glDeleteRenderbuffers(1, &color);
            CGLSetCurrentContext(nullptr);
            CGLDestroyContext(context);
        }
    }

    GLuint framebuffer = 0;

private:
    CGLContextObj context = nullptr;
    GLuint color = 0;
};

double saw(double phase)
{
    // A short harmonic sum keeps the oscillators band-limited.
    double value = 0;
    for (int harmonic = 1; harmonic <= 5; ++harmonic) {
        value += std::sin(phase * harmonic) / harmonic;
    }
    return value;
}

std::vector<float> soundtrack()
{
    constexpr int beatSamples = sampleRate / 2;
    constexpr int eighthSamples = beatSamples / 2;
    constexpr std::array<double, 8> bassNotes{55.0, 55.0, 65.41, 73.42, 43.65, 43.65, 49.0, 52.0};
    constexpr double chords[3][3] = {
        {220.0, 261.63, 329.63}, {174.61, 220.0, 261.63}, {196.0, 246.94, 293.66}
    };
    std::vector<float> audio(totalFrames * samplesPerFrame * 2);
    uint32_t noiseState = 0x9f21b812;
    double previousNoise = 0;
    for (int sample = 0; sample < totalFrames * samplesPerFrame; ++sample) {
        const int beat = sample / beatSamples;
        const int bar = beat / 4;
        const double time = static_cast<double>(sample) / sampleRate;
        const double beatTime = (sample % beatSamples) / static_cast<double>(sampleRate);
        const double eighthTime = (sample % eighthSamples) / static_cast<double>(sampleRate);
        const double barTime = (sample % (4 * beatSamples)) / static_cast<double>(sampleRate);
        noiseState = noiseState * 1664525u + 1013904223u;
        const double noise = (noiseState >> 8) / 8388608.0 - 1.0;
        const double highNoise = noise - previousNoise;
        previousNoise = noise;

        const double kick = 0.58 * std::exp(-16 * beatTime) *
            std::sin(tau * (45 * beatTime + 3 * (1 - std::exp(-42 * beatTime))));
        double snare = 0;
        if (beat % 2 == 1) {
            snare = std::exp(-23 * beatTime) *
                (0.27 * noise + 0.13 * std::sin(tau * 177 * beatTime));
        }
        const double hatLevel = sample % beatSamples < eighthSamples ? 0.10 : 0.075;
        const double hat = hatLevel * highNoise * std::exp(-65 * eighthTime);
        const double bassEnvelope = std::min(1.0, eighthTime * 125) * std::exp(-6 * eighthTime);
        const double bass = 0.25 * bassEnvelope *
            saw(tau * bassNotes[(sample / eighthSamples) % bassNotes.size()] * eighthTime);
        double leftChord = 0;
        double rightChord = 0;
        for (double note : chords[bar % std::size(chords)]) {
            leftChord += saw(tau * note * time);
            rightChord += saw(tau * note * 1.002 * time + 0.29);
        }
        const double chordEnvelope = (0.023 + 0.010 * bar) *
            std::min({1.0, barTime * 12, (2.0 - barTime) * 12});
        const double main = kick + snare + hat + bass;
        audio[sample * 2] = static_cast<float>(std::clamp(main + chordEnvelope * leftChord, -1.0, 1.0));
        audio[sample * 2 + 1] = static_cast<float>(std::clamp(main + chordEnvelope * rightChord, -1.0, 1.0));
    }
    return audio;
}

struct FrameScore {
    double score;
    int rejection;
};

FrameScore evaluate(const std::vector<uint8_t>& pixels, int frameWidth, int frameHeight, int channels)
{
    const int count = (frameWidth / 2) * (frameHeight / 2);
    constexpr double blackLevel = 0.03 * 255;
    constexpr double whiteLevel = 0.97 * 255;
    std::array<double, 3> sums{};
    std::array<double, 3> squares{};
    std::array<int, 3> minimum{255, 255, 255};
    std::array<int, 3> maximum{};
    int aboveBlack = 0;
    int belowWhite = 0;
    int visibleEdges = 0;
    double edges = 0;
    for (int y = 0; y < frameHeight; y += 2) {
        for (int x = 0; x < frameWidth; x += 2) {
            const auto* pixel = &pixels[(y * frameWidth + x) * channels];
            const double luma = 0.2126 * pixel[0] + 0.7152 * pixel[1] + 0.0722 * pixel[2];
            aboveBlack += luma >= blackLevel;
            belowWhite += luma <= whiteLevel;
            int horizontalEdge = 0;
            int verticalEdge = 0;
            for (int channel = 0; channel < 3; ++channel) {
                const int value = pixel[channel];
                sums[channel] += value;
                squares[channel] += value * value;
                minimum[channel] = std::min(minimum[channel], value);
                maximum[channel] = std::max(maximum[channel], value);
                horizontalEdge = std::max(horizontalEdge, std::abs(value - pixel[channels + channel]));
                verticalEdge = std::max(verticalEdge, std::abs(value - pixel[frameWidth * channels + channel]));
            }
            edges += horizontalEdge + verticalEdge;
            visibleEdges += std::max(horizontalEdge, verticalEdge) >= 2;
        }
    }

    double deviation = 0;
    int range = 0;
    for (int channel = 0; channel < 3; ++channel) {
        const double mean = sums[channel] / count;
        range = std::max(range, maximum[channel] - minimum[channel]);
        deviation = std::max(deviation, std::sqrt(std::max(0.0, squares[channel] / count - mean * mean)) / 255);
    }
    const double detail = edges / (2 * count * 255.0);
    const double score = deviation + detail;
    // Channel contrast and sparse edges preserve dark or nearly isoluminant structures.
    const bool flat = (range <= 1 && visibleEdges == 0) ||
        (deviation < 0.001 && detail < 0.0001 && visibleEdges < count / 5000);
    if (flat && aboveBlack <= count / 100) return {score, black};
    if (flat && belowWhite <= count / 100) return {score, white};
    if (flat) return {score, uniform};
    return {score, ok};
}

std::vector<uint8_t> makeCard(const std::vector<uint8_t>& rgba)
{
    std::array<float, 256> linear{};
    std::array<uint8_t, 65536> srgb{};
    for (size_t i = 0; i < linear.size(); ++i) {
        const float value = i / 255.0f;
        linear[i] = value <= 0.04045f ? value / 12.92f : std::pow((value + 0.055f) / 1.055f, 2.4f);
    }
    for (size_t i = 0; i < srgb.size(); ++i) {
        const float value = i / 65535.0f;
        const float encoded = value <= 0.0031308f ? 12.92f * value : 1.055f * std::pow(value, 1.0f / 2.4f) - 0.055f;
        srgb[i] = static_cast<uint8_t>(std::lround(encoded * 255.0f));
    }

    // A 2 by 2 area filter in linear light. OpenGL's first row is the bottom.
    std::vector<uint8_t> rgb(cardWidth * cardHeight * 3);
    for (int y = 0; y < cardHeight; ++y) {
        const int lowerRow = (height - 2 - y * 2) * width * 4;
        for (int x = 0; x < cardWidth; ++x) {
            const auto* area = &rgba[lowerRow + x * 8];
            for (int channel = 0; channel < 3; ++channel) {
                const float sum = linear[area[channel]] + linear[area[channel + 4]] +
                    linear[area[channel + width * 4]] + linear[area[channel + width * 4 + 4]];
                rgb[(y * cardWidth + x) * 3 + channel] = srgb[std::lround(sum * (65535.0f / 4))];
            }
        }
    }

    return rgb;
}

int writeCard(const char* path, const std::vector<uint8_t>& rgb)
{
    uint8_t* encoded = nullptr;
    const size_t bytes = WebPEncodeRGB(rgb.data(), cardWidth, cardHeight, cardWidth * 3, 75, &encoded);
    if (!bytes) return fatal;
    std::vector<uint8_t> decoded(rgb.size());
    if (!WebPDecodeRGBInto(encoded, bytes, decoded.data(), decoded.size(), cardWidth * 3)) {
        WebPFree(encoded);
        return fatal;
    }
    const int rejection = evaluate(decoded, cardWidth, cardHeight, 3).rejection;
    if (rejection != ok) {
        WebPFree(encoded);
        return rejection;
    }
    std::ofstream file(path, std::ios::binary);
    file.write(reinterpret_cast<const char*>(encoded), bytes);
    file.close();
    WebPFree(encoded);
    if (!file.good()) {
        std::perror(path);
        return fatal;
    }
    return ok;
}

void checkExistingCards(bool visible)
{
    std::vector<uint8_t> decoded(cardWidth * cardHeight * 3);
    for (std::string path; std::getline(std::cin, path);) {
        std::ifstream file(path, std::ios::binary);
        if (!file) continue;
        const std::vector<uint8_t> data{std::istreambuf_iterator<char>(file), {}};
        int w = 0;
        int h = 0;
        if (WebPGetInfo(data.data(), data.size(), &w, &h) && w == cardWidth && h == cardHeight &&
            WebPDecodeRGBInto(data.data(), data.size(), decoded.data(), decoded.size(), cardWidth * 3) &&
            (!visible || evaluate(decoded, cardWidth, cardHeight, 3).rejection == ok)) {
            std::cout << path << '\n';
        }
    }
}

void presetLoadFailed(const char*, const char* message, void* flag)
{
    *static_cast<bool*>(flag) = true;
    std::fprintf(stderr, "%s\n", message);
}
} // namespace

int main(int argc, char** argv)
{
    if (argc == 2 && (std::strcmp(argv[1], "--check") == 0 || std::strcmp(argv[1], "--check-visible") == 0)) {
        checkExistingCards(std::strcmp(argv[1], "--check-visible") == 0);
        return ok;
    }
    if (argc < 3) {
        std::fprintf(stderr, "Usage: preview-renderer PRESET OUTPUT.webp [TEXTURE_DIR...]\n");
        return fatal;
    }

    std::setvbuf(stdout, nullptr, _IOLBF, 0);
    OffscreenContext gl;
    if (!gl.initialize()) return fatal;
    projectm_handle projectM = projectm_create();
    if (!projectM) {
        std::fprintf(stderr, "Could not initialize projectM\n");
        return fatal;
    }
    std::srand(42);
    projectm_set_fps(projectM, framesPerSecond);
    projectm_set_window_size(projectM, width, height);
    projectm_set_easter_egg(projectM, 0);
    projectm_set_preset_locked(projectM, true);

    std::vector<const char*> paths(argv + 3, argv + argc);
    projectm_set_texture_search_paths(projectM, paths.data(), paths.size());
    bool failed = false;
    projectm_set_preset_switch_failed_event_callback(projectM, presetLoadFailed, &failed);
    projectm_load_preset_file(projectM, argv[1], false);
    if (failed) {
        projectm_destroy(projectM);
        return loadFailed;
    }

    const auto audio = soundtrack();
    FrameScore rejected{-1, uniform};
    std::vector<uint8_t> readback(width * height * 4);
    struct Candidate {
        double score;
        std::vector<uint8_t> pixels;
    };
    std::vector<Candidate> candidates;
    for (int frame = 1; frame <= totalFrames; ++frame) {
        projectm_pcm_add_float(projectM, &audio[(frame - 1) * samplesPerFrame * 2],
                               samplesPerFrame, PROJECTM_STEREO);
        glBindFramebuffer(GL_DRAW_FRAMEBUFFER, gl.framebuffer);
        projectm_opengl_render_frame(projectM);

        if (frame < 2 * framesPerSecond || frame % framesPerSecond != 0) continue;
        glBindFramebuffer(GL_READ_FRAMEBUFFER, gl.framebuffer);
        glReadBuffer(GL_COLOR_ATTACHMENT0);
        glReadPixels(0, 0, width, height, GL_RGBA, GL_UNSIGNED_BYTE, readback.data());
        const FrameScore quality = evaluate(readback, width, height, 4);
        if (quality.rejection == ok) {
            candidates.push_back({quality.score, makeCard(readback)});
        } else if (quality.score > rejected.score) {
            rejected = quality;
        }
    }
    projectm_destroy(projectM);
    if (candidates.empty()) return rejected.rejection;
    std::stable_sort(candidates.begin(), candidates.end(),
                     [](const auto& a, const auto& b) { return a.score > b.score; });
    int bestRejection = ok;
    for (const auto& candidate : candidates) {
        const int result = writeCard(argv[2], candidate.pixels);
        if (result == ok || result == fatal) return result;
        if (bestRejection == ok) bestRejection = result;
    }
    return bestRejection;
}
