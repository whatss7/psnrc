#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <fstream>
#include <iostream>
#include <iterator>
#include <memory>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace psnrc {

using color_t = std::uint32_t;

struct Pixel {
    color_t r, g, b;
    Pixel() : r(0), g(0), b(0) {}
    Pixel(color_t r, color_t g, color_t b) : r(r), g(g), b(b) {}
};

struct Picture {
    std::size_t width;
    std::size_t height;
    color_t pixel_max;
    std::vector<Pixel> pixels;

    Picture() : width(0), height(0), pixel_max(255), pixels() {}
    Picture(std::size_t height, std::size_t width,
            const std::vector<Pixel> &pixels, color_t pixel_max = 255)
        : width(width), height(height), pixel_max(pixel_max), pixels(pixels) {}

    Pixel &operator[](std::size_t index) { return pixels[index]; }
    const Pixel &operator[](std::size_t index) const { return pixels[index]; }
    std::size_t size() const { return width * height; }
};

class ImageParser {
public:
    virtual ~ImageParser() = default;

    // Parse a picture from the input stream. Can throw std::invalid_argument to
    // report a failed parse.
    virtual Picture parse(std::istream &in) const = 0;
};

class PpmParser : public ImageParser {
public:
    Picture parse(std::istream &in) const override;

private:
    enum class State {
        MAGIC,
        WIDTH,
        HEIGHT,
        MAX_VALUE,
        ASCII_CONTENT,
        BINARY_CONTENT,
    };

    enum class NumberParseResult {
        SUCCESS,
        EOF_ENCOUNTERED,
        INVALID_NUMBER,
    };

    template <typename T>
    NumberParseResult parse_number(std::istream &in, T &output) const {
        T number = 0;
        bool has_context = false;
        while (true) {
            int ch = in.get();
            if (ch == std::char_traits<char>::eof()) {
                if (has_context) {
                    output = number;
                    return NumberParseResult::SUCCESS;
                } else {
                    return NumberParseResult::EOF_ENCOUNTERED;
                }
            } else if (std::isspace(ch)) {
                if (has_context) {
                    output = number;
                    return NumberParseResult::SUCCESS;
                }
            } else if (std::isdigit(ch)) {
                number = number * 10 + ch - '0';
                has_context = true;
            } else {
                return NumberParseResult::INVALID_NUMBER;
            }
        }
    }
};

Picture PpmParser::parse(std::istream &in) const {
    std::vector<Pixel> result;
    State state = State::MAGIC;
    std::size_t width = 0;
    std::size_t height = 0;
    color_t pixel_max = 0;
    bool has_context = false;
    std::string magic;

    Pixel partial_pixel;
    color_t append_color = 0;
    std::size_t append_count = 0;

    auto append_pix = [&result, &append_count, &partial_pixel,
                       &append_color]() {
        switch (append_count % 3) {
        case 0:
            partial_pixel.r = append_color;
            break;
        case 1:
            partial_pixel.g = append_color;
            break;
        case 2:
            partial_pixel.b = append_color;
            result.push_back(partial_pixel);
            partial_pixel = Pixel();
            break;
        }
        append_count++;
        append_color = 0;
    };

    bool finished = false;
    while (!finished) {
        switch (state) {
        case State::MAGIC: {
            int ch = in.get();
            if (ch == std::char_traits<char>::eof()) {
                throw std::invalid_argument("Unexpected EOF.");
            } else if (std::isspace(ch)) {
                if (has_context) {
                    if (magic == "P3" || magic == "P6") {
                        state = State::WIDTH;
                    } else {
                        throw std::invalid_argument(
                            "Invalid magic number, found \"" + magic +
                            "\", expected \"P3\" or \"P6\"");
                    }
                }
            } else {
                magic += static_cast<char>(ch);
                has_context = true;
            }
            break;
        }
        case State::WIDTH:
            if (parse_number(in, width) == NumberParseResult::SUCCESS) {
                state = State::HEIGHT;
            } else {
                throw std::invalid_argument("Invalid width.");
            }
            break;
        case State::HEIGHT:
            if (parse_number(in, height) == NumberParseResult::SUCCESS) {
                state = State::MAX_VALUE;
            } else {
                throw std::invalid_argument("Invalid height.");
            }
            break;
        case State::MAX_VALUE:
            if (parse_number(in, pixel_max) == NumberParseResult::SUCCESS) {
                if (magic == "P3") {
                    state = State::ASCII_CONTENT;
                } else if (magic == "P6") {
                    state = State::BINARY_CONTENT;
                } else {
                    throw std::invalid_argument(
                        "Invalid magic number, found \"" + magic +
                        "\", expected \"P3\" or \"P6\"");
                }
            } else {
                throw std::invalid_argument("Invalid max value.");
            }
            break;
        case State::ASCII_CONTENT: {
            NumberParseResult result = parse_number(in, append_color);
            if (result == NumberParseResult::SUCCESS) {
                append_pix();
            } else if (result == NumberParseResult::EOF_ENCOUNTERED) {
                finished = true;
            } else {
                throw std::invalid_argument("Invalid PPM content.");
            }
            break;
        }
        case State::BINARY_CONTENT: {
            int ch = in.get();
            if (ch == std::char_traits<char>::eof()) {
                finished = true;
            } else {
                append_color = ch;
                append_pix();
            }
            break;
        }
        default:
            throw std::logic_error("Invalid parser state.");
        }
    }
    if (append_count % 3 != 0) {
        throw std::invalid_argument("Incomplete pixel.");
    }
    if (result.size() != height * width) {
        throw std::invalid_argument("Pixel count doesn't match picture size.");
    }
    return Picture(height, width, result, pixel_max);
}

class ParserRegistry {
public:
    ParserRegistry() = default;

    void register_parser(std::unique_ptr<ImageParser> parser) {
        parsers.push_back(std::move(parser));
    }

    Picture parse(std::istream &in) const {
        if (parsers.empty()) {
            throw std::logic_error("No parser registered.");
        }
        const std::string data{std::istreambuf_iterator<char>(in),
                               std::istreambuf_iterator<char>()};
        for (const auto &parser : parsers) {
            std::istringstream stream(data);
            try {
                return parser->parse(stream);
            } catch (const std::invalid_argument &) {
            }
        }
        // All parse failed, let the first parser give an error.
        std::istringstream stream(data);
        return parsers.front()->parse(stream);
    }

private:
    std::vector<std::unique_ptr<ImageParser>> parsers;
};

struct MetricResult {
    double value = 0.0;
    std::vector<double> pixel_differences;
    double max_difference = 0.0;
};

class ImageMetric {
public:
    virtual ~ImageMetric() = default;
    virtual const char *name() const = 0;
    virtual MetricResult evaluate(const Picture &a, const Picture &b) const = 0;
};

class PsnrMetric : public ImageMetric {
public:
    const char *name() const override { return "psnr"; }
    MetricResult evaluate(const Picture &a, const Picture &b) const override {
        MetricResult result;
        auto diff = [](Pixel a, Pixel b, color_t pma, color_t pmb) {
            auto diff_internal = [pma, pmb](color_t a, color_t b) {
                double af = double(a) / pma;
                double bf = double(b) / pmb;
                return (af - bf) * (af - bf);
            };
            return (diff_internal(a.r, b.r) + diff_internal(a.g, b.g) +
                    diff_internal(a.b, b.b)) /
                   3;
        };

        double mse = 0;
        result.pixel_differences.reserve(a.size());
        for (std::size_t i = 0; i < a.size(); i++) {
            double diff_val = diff(a[i], b[i], a.pixel_max, b.pixel_max);
            mse += diff_val;
            result.pixel_differences.push_back(diff_val);
            result.max_difference = std::max(result.max_difference, diff_val);
        }
        mse /= a.size();
        result.value = -10 * std::log10(mse);
        return result;
    }
};

class MetricRegistry {
public:
    MetricRegistry() {}

    void register_metric(std::unique_ptr<ImageMetric> metric) {
        metrics.push_back(std::move(metric));
    }

    const ImageMetric &get(const std::string &name) const {
        for (const auto &metric : metrics) {
            if (name == metric->name()) {
                return *metric;
            }
        }
        throw std::invalid_argument("Unknown metric \"" + name + "\".");
    }

private:
    std::vector<std::unique_ptr<ImageMetric>> metrics;
};

bool load_picture(const char *path, const char *ordinal,
                  const ParserRegistry &parsers, Picture &result) {
    std::ifstream stream(path, std::ios::binary);
    if (!stream) {
        std::cerr << "error: Failed to open " << ordinal << " picture \""
                  << path << "\".\n";
        return false;
    }
    try {
        result = parsers.parse(stream);
    } catch (const std::invalid_argument &ex) {
        std::cerr << "error: Failed to parse " << ordinal << " picture \""
                  << path << "\": " << ex.what() << "\n";
        return false;
    }
    stream.close();
    return true;
}

bool write_difference_image(const char *path, const Picture &source,
                            const MetricResult &result) {
    if (result.max_difference < 1e-8) {
        std::cerr << "PSNR too high, not outputing diff image.\n";
        return true;
    }
    std::ofstream stream(path, std::ios::binary);
    if (!stream) {
        std::cerr << "error: failed to open 3rd picture \"" << path << "\".\n";
        return false;
    }
    stream << "P3\n" << source.width << " " << source.height << "\n255\n";
    for (std::size_t i = 0; i < result.pixel_differences.size(); i++) {
        for (std::size_t j = 0; j < 3; j++) {
            stream << color_t(std::round(result.pixel_differences[i] /
                                         result.max_difference * 255))
                   << (j == 2 ? '\n' : ' ');
        }
    }
    stream.close();
    return true;
}

} // namespace psnrc

int main(int argc, const char **argv) {
    if (argc != 3 && argc != 4) {
        std::cerr << "error: " << argv[0] << " takes 2-3 arguments, but "
                  << argc - 1 << " was given.\n";
        return -1;
    }

    psnrc::ParserRegistry parsers;
    parsers.register_parser(
        std::unique_ptr<psnrc::PpmParser>(new psnrc::PpmParser()));
    psnrc::Picture pic1;
    if (!psnrc::load_picture(argv[1], "1st", parsers, pic1)) {
        return -1;
    }
    psnrc::Picture pic2;
    if (!psnrc::load_picture(argv[2], "2nd", parsers, pic2)) {
        return -1;
    }
    if (pic1.height != pic2.height || pic1.width != pic2.width) {
        std::cerr << "error: Picture sizes don't match: " << pic1.width << "x"
                  << pic1.height << " vs " << pic2.width << "x" << pic2.height
                  << "\n";
        return -1;
    }

    psnrc::MetricRegistry metrics;
    metrics.register_metric(
        std::unique_ptr<psnrc::PsnrMetric>(new psnrc::PsnrMetric()));
    const psnrc::ImageMetric &metric = metrics.get("psnr");
    psnrc::MetricResult result = metric.evaluate(pic1, pic2);
    std::cout << result.value << "\n";

    if (argc == 4) {
        if (!psnrc::write_difference_image(argv[3], pic1, result)) {
            return -1;
        }
    }
    return 0;
}
