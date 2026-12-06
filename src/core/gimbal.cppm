export module core.gimbal;

import std;
import core.text;
import core.defaults;

export struct trf_header {
    std::array<char, 4> magic{'T', 'R', 'F', '1'};
    std::int32_t accuracy = 15;
    std::int32_t shakiness = 10;
    std::int32_t step_size = 6;
    double threshold = 0.0;
};

export struct trf_data {
    bool valid = false;
    trf_header header;
    int frame_width = 0;
    int frame_height = 0;
    double center_x = 0.0;
    double center_y = 0.0;
    double spread_x = 100.0;
    double spread_y = 100.0;
    std::int16_t field_size = 32;
    std::vector<std::int32_t> frame_ids;
    std::vector<std::uint8_t> has_motion;
    std::vector<double> x;
    std::vector<double> y;
    std::vector<double> angle;
};

export struct trajectory {
    std::vector<double> shift_x;
    std::vector<double> shift_y;
    std::vector<double> shift_angle;
};

struct trf_landmark {
    std::int16_t vx = 0;
    std::int16_t vy = 0;
    std::int16_t fx = 0;
    std::int16_t fy = 0;
    std::int16_t field_size = 32;
    double contrast = 0.0;
    double match = 0.0;
};

struct motion_scratch {
    std::vector<double> vx;
    std::vector<double> vy;
    std::vector<double> residuals;
    std::vector<std::size_t> inliers;
};

static constexpr std::size_t trf_header_bytes = 24;
static constexpr std::size_t trf_landmark_bytes = 26;
static constexpr std::int32_t trf_maximum_landmarks = 100000;

static trf_header decode_trf_header(std::span<const std::uint8_t> raw) noexcept {
    trf_header h;
    std::memcpy(h.magic.data(), raw.data(), 4);
    h.accuracy = read_le<std::int32_t>(raw, 4);
    h.shakiness = read_le<std::int32_t>(raw, 8);
    h.step_size = read_le<std::int32_t>(raw, 12);
    h.threshold = read_le<double>(raw, 16);
    return h;
}

static std::array<std::uint8_t, trf_header_bytes> encode_trf_header(const trf_header& h) noexcept {
    std::array<std::uint8_t, trf_header_bytes> raw{};
    std::memcpy(raw.data(), h.magic.data(), 4);
    write_le(raw, 4, h.accuracy);
    write_le(raw, 8, h.shakiness);
    write_le(raw, 12, h.step_size);
    write_le(raw, 16, h.threshold);
    return raw;
}

static trf_landmark decode_trf_landmark(std::span<const std::uint8_t> raw, std::size_t offset) noexcept {
    return trf_landmark{
        read_le<std::int16_t>(raw, offset + 0),
        read_le<std::int16_t>(raw, offset + 2),
        read_le<std::int16_t>(raw, offset + 4),
        read_le<std::int16_t>(raw, offset + 6),
        read_le<std::int16_t>(raw, offset + 8),
        read_le<double>(raw, offset + 10),
        read_le<double>(raw, offset + 18)
    };
}

static void encode_trf_landmark(const trf_landmark& lm, std::span<std::uint8_t> raw, std::size_t offset) noexcept {
    write_le(raw, offset + 0, lm.vx);
    write_le(raw, offset + 2, lm.vy);
    write_le(raw, offset + 4, lm.fx);
    write_le(raw, offset + 6, lm.fy);
    write_le(raw, offset + 8, lm.field_size);
    write_le(raw, offset + 10, lm.contrast);
    write_le(raw, offset + 18, lm.match);
}

static double median_inplace(std::span<double> values) {
    if (values.empty()) return 0.0;
    std::size_t mid = values.size() / 2;
    std::nth_element(values.begin(), values.begin() + std::ptrdiff_t(mid), values.end());
    if (values.size() & 1) return values[mid];
    double lower = *std::max_element(values.begin(), values.begin() + std::ptrdiff_t(mid));
    return 0.5 * (values[mid] + lower);
}

static double median5(double a, double b, double c, double d, double e) noexcept {
    auto order = [](double& x, double& y) { if (x > y) std::swap(x, y); };
    order(a, b);
    order(c, d);
    if (a > c) { std::swap(a, c); std::swap(b, d); }
    a = e;
    order(a, b);
    if (a > c) { std::swap(a, c); std::swap(b, d); }
    return std::min(b, c);
}

static std::tuple<double, double, double> estimate_rigid_motion(std::span<const trf_landmark> landmarks,
                                                                motion_scratch& scratch) {
    if (landmarks.empty()) return {0.0, 0.0, 0.0};

    scratch.vx.clear();
    scratch.vy.clear();
    scratch.residuals.clear();
    scratch.inliers.clear();

    for (const auto& lm : landmarks) {
        scratch.vx.push_back(lm.vx);
        scratch.vy.push_back(lm.vy);
    }
    double med_vx = median_inplace(scratch.vx);
    double med_vy = median_inplace(scratch.vy);

    for (const auto& lm : landmarks) {
        scratch.residuals.push_back(std::hypot(lm.vx - med_vx, lm.vy - med_vy));
    }
    double inlier_limit = std::max(3.5, 2.5 * 1.4826 * median_inplace(scratch.residuals));

    double wsum = 0.0, mx = 0.0, my = 0.0, mvx = 0.0, mvy = 0.0;
    for (std::size_t i = 0; i < landmarks.size(); ++i) {
        double res = std::hypot(landmarks[i].vx - med_vx, landmarks[i].vy - med_vy);
        if (res <= inlier_limit) {
            scratch.inliers.push_back(i);
            double w = std::max(0.05, landmarks[i].contrast) / (1.0 + std::max(0.0, landmarks[i].match));
            wsum += w;
            mx += w * landmarks[i].fx;
            my += w * landmarks[i].fy;
            mvx += w * landmarks[i].vx;
            mvy += w * landmarks[i].vy;
        }
    }

    if (scratch.inliers.size() < 4 || wsum <= 1e-9) return {med_vx, med_vy, 0.0};

    mx /= wsum;
    my /= wsum;
    mvx /= wsum;
    mvy /= wsum;

    double num = 0.0, den = 0.0;
    for (std::size_t i : scratch.inliers) {
        double w = std::max(0.05, landmarks[i].contrast) / (1.0 + std::max(0.0, landmarks[i].match));
        double px = landmarks[i].fx - mx;
        double py = landmarks[i].fy - my;
        num += w * (px * (landmarks[i].vy - mvy) - py * (landmarks[i].vx - mvx));
        den += w * (px * px + py * py);
    }

    double fda = std::clamp(den > 100.0 ? num / den : 0.0, -0.10, 0.10);
    return {mvx + fda * my, mvy - fda * mx, fda};
}

static void finalize_motion_path(trf_data& data,
                                 std::vector<double>& dx,
                                 std::vector<double>& dy,
                                 std::vector<double>& da) {
    std::size_t n = data.frame_ids.size();
    data.x.assign(n, 0.0);
    data.y.assign(n, 0.0);
    data.angle.assign(n, 0.0);
    if (n < 3) return;

    for (std::size_t t = 0; t < n; ++t) {
        if (da[t] != 0.0) {
            dx[t] -= da[t] * data.center_y;
            dy[t] += da[t] * data.center_x;
        }
    }
    for (std::size_t t = 2; t + 2 < n; ++t) {
        double mx = median5(dx[t - 2], dx[t - 1], dx[t], dx[t + 1], dx[t + 2]);
        double my = median5(dy[t - 2], dy[t - 1], dy[t], dy[t + 1], dy[t + 2]);
        double ma = median5(da[t - 2], da[t - 1], da[t], da[t + 1], da[t + 2]);
        if (std::abs(dx[t] - mx) > 45.0) dx[t] = mx;
        if (std::abs(dy[t] - my) > 45.0) dy[t] = my;
        if (std::abs(da[t] - ma) > 0.05) da[t] = ma;
    }
    for (std::size_t t = 1; t < n; ++t) {
        data.x[t] = data.x[t - 1] + dx[t];
        data.y[t] = data.y[t - 1] + dy[t];
        data.angle[t] = data.angle[t - 1] + da[t];
    }
    data.valid = true;
}

static void convolve_reflected(std::span<const double> src,
                               std::span<const double> kernel,
                               int radius,
                               std::vector<double>& dst) {
    int count = int(src.size());
    dst.resize(std::size_t(count));
    auto sample = [&](int idx) noexcept {
        if (idx < 0) return 2.0 * src[0] - src[std::size_t(std::min(count - 1, -idx))];
        if (idx >= count) {
            return 2.0 * src[std::size_t(count - 1)] -
                   src[std::size_t(std::max(0, 2 * (count - 1) - idx))];
        }
        return src[std::size_t(idx)];
    };
    auto eval_edge = [&](int i) {
        double sum = 0.0;
        for (int k = -radius; k <= radius; ++k) sum += kernel[std::size_t(k + radius)] * sample(i + k);
        dst[std::size_t(i)] = sum;
    };

    if (count <= 2 * radius + 1) {
        for (int i = 0; i < count; ++i) eval_edge(i);
        return;
    }
    for (int i = 0; i < radius; ++i) eval_edge(i);

    const int interior_end = count - radius;
    const int width = 2 * radius + 1;
    for (int i = radius; i < interior_end; ++i) {
        std::size_t base = std::size_t(i - radius);
        double sum = 0.0;
        for (int j = 0; j < width; ++j) sum += kernel[std::size_t(j)] * src[base + std::size_t(j)];
        dst[std::size_t(i)] = sum;
    }
    for (int i = interior_end; i < count; ++i) eval_edge(i);
}

static std::vector<double> smooth_zero_phase(const std::vector<double>& signal, int radius) {
    int count = int(signal.size());
    if (count <= 2 || radius <= 1) return signal;

    double sigma1 = std::max(1.0, radius * 0.52);
    double inv1 = 0.5 / (sigma1 * sigma1);
    double m0 = 0.0, m2 = 0.0, m4 = 0.0;
    std::vector<double> gauss(std::size_t(2 * radius + 1));
    std::vector<double> kernel1(std::size_t(2 * radius + 1));

    for (int k = -radius; k <= radius; ++k) {
        double w = std::exp(-double(k * k) * inv1);
        double k2 = double(k * k);
        gauss[std::size_t(k + radius)] = w;
        m0 += w;
        m2 += w * k2;
        m4 += w * k2 * k2;
    }

    double denom = m0 * m4 - m2 * m2;
    for (int k = -radius; k <= radius; ++k) {
        std::size_t idx = std::size_t(k + radius);
        kernel1[idx] = denom > 1e-12 ? gauss[idx] * (m4 - m2 * double(k * k)) / denom : gauss[idx] / m0;
    }

    std::vector<double> pass1;
    convolve_reflected(signal, kernel1, radius, pass1);

    int radius2 = std::max(2, radius / 2);
    double sigma2 = std::max(1.0, radius2 * 0.5);
    double inv2 = 0.5 / (sigma2 * sigma2);
    double wsum = 0.0;
    std::vector<double> kernel2(std::size_t(2 * radius2 + 1));
    for (int k = -radius2; k <= radius2; ++k) {
        double w = std::exp(-double(k * k) * inv2);
        kernel2[std::size_t(k + radius2)] = w;
        wsum += w;
    }
    for (double& w : kernel2) w /= wsum;

    std::vector<double> output;
    convolve_reflected(pass1, kernel2, radius2, output);
    return output;
}

export result<trf_data> parse_trf(std::span<const std::uint8_t> bytes,
                                  int frame_width = 0,
                                  int frame_height = 0) {
    if (bytes.size() < trf_header_bytes) return fail("Invalid TRF header");

    trf_data data;
    data.header = decode_trf_header(bytes.first(trf_header_bytes));
    if (std::memcmp(data.header.magic.data(), "TRF1", 4) != 0) {
        return fail("Unsupported TRF magic");
    }

    std::size_t offset = trf_header_bytes;
    double min_x = 1e9, max_x = -1e9, min_y = 1e9, max_y = -1e9;
    std::vector<double> field_sizes;
    field_sizes.reserve(200);

    std::vector<trf_landmark> landmarks;
    motion_scratch scratch;
    std::vector<double> dx, dy, da;

    while (bytes.size() - offset >= 8) {
        std::int32_t frame_id = read_le<std::int32_t>(bytes, offset);
        std::int32_t count = read_le<std::int32_t>(bytes, offset + 4);
        offset += 8;
        if (count < 0) break;

        std::int32_t take = std::min(count, trf_maximum_landmarks);
        std::size_t total_bytes = std::size_t(count) * trf_landmark_bytes;
        if (total_bytes > bytes.size() - offset) break;

        landmarks.clear();
        landmarks.reserve(std::size_t(take));
        for (std::int32_t i = 0; i < take; ++i) {
            auto lm = decode_trf_landmark(bytes, offset + std::size_t(i) * trf_landmark_bytes);
            min_x = std::min<double>(min_x, lm.fx);
            max_x = std::max<double>(max_x, lm.fx);
            min_y = std::min<double>(min_y, lm.fy);
            max_y = std::max<double>(max_y, lm.fy);
            landmarks.push_back(lm);
        }
        offset += total_bytes;

        if (!landmarks.empty() && field_sizes.size() < 200) field_sizes.push_back(landmarks[0].field_size);
        data.frame_ids.push_back(frame_id);
        data.has_motion.push_back(landmarks.empty() ? 0 : 1);

        auto [fdx, fdy, fda] = estimate_rigid_motion(landmarks, scratch);
        dx.push_back(fdx);
        dy.push_back(fdy);
        da.push_back(fda);
    }

    if (data.frame_ids.size() < 3 || (frame_width <= 0 && (max_x <= min_x || max_y <= min_y))) {
        data.x.assign(data.frame_ids.size(), 0.0);
        data.y.assign(data.frame_ids.size(), 0.0);
        data.angle.assign(data.frame_ids.size(), 0.0);
        return data;
    }

    if (frame_width > 0 && frame_height > 0) {
        data.frame_width = frame_width;
        data.frame_height = frame_height;
        data.center_x = 0.5 * frame_width;
        data.center_y = 0.5 * frame_height;
        data.spread_x = std::max(100.0, 0.42 * frame_width);
        data.spread_y = std::max(100.0, 0.42 * frame_height);
    } else {
        data.frame_width = int(std::lround(max_x + min_x));
        data.frame_height = int(std::lround(max_y + min_y));
        data.center_x = 0.5 * (min_x + max_x);
        data.center_y = 0.5 * (min_y + max_y);
        data.spread_x = std::max(100.0, 0.42 * (max_x - min_x));
        data.spread_y = std::max(100.0, 0.42 * (max_y - min_y));
    }
    data.field_size = field_sizes.empty()
        ? 32
        : static_cast<std::int16_t>(std::clamp<long long>(std::llround(median_inplace(field_sizes)), 16, 256));

    finalize_motion_path(data, dx, dy, da);
    return data;
}

export trajectory solve_trajectory(const trf_data& data,
                                   const gimbal_settings& settings,
                                   std::span<const double> nudge_x = {},
                                   std::span<const double> nudge_y = {},
                                   std::span<const double> nudge_angle = {}) {
    std::size_t count = data.x.size();
    trajectory traj{
        std::vector<double>(count, 0.0),
        std::vector<double>(count, 0.0),
        std::vector<double>(count, 0.0)
    };
    if (!data.valid || count < 3) return traj;

    int radius = std::max(3, settings.radius);
    auto smooth_x = smooth_zero_phase(data.x, radius);
    auto smooth_y = smooth_zero_phase(data.y, radius);
    auto smooth_angle = smooth_zero_phase(data.angle, radius);

    auto soft_clamp = [](double value, double limit) {
        return limit <= 0.0 ? value : limit * std::tanh(value / limit);
    };

    for (std::size_t t = 0; t < count; ++t) {
        double ox = t < nudge_x.size() ? nudge_x[t] : 0.0;
        double oy = t < nudge_y.size() ? nudge_y[t] : 0.0;
        double oa = t < nudge_angle.size() ? nudge_angle[t] : 0.0;

        traj.shift_x[t] = soft_clamp((data.x[t] - smooth_x[t]) * settings.strength + ox, settings.max_shift);
        traj.shift_y[t] = soft_clamp((data.y[t] - smooth_y[t]) * settings.strength + oy, settings.max_shift);
        traj.shift_angle[t] = soft_clamp((data.angle[t] - smooth_angle[t]) * settings.strength + oa, settings.max_angle);
    }

    const double base_x = traj.shift_x[0];
    const double base_y = traj.shift_y[0];
    const double base_angle = traj.shift_angle[0];
    for (std::size_t t = 0; t < std::min<std::size_t>(count, 8); ++t) {
        double weight = 1.0 - double(t) / 8.0;
        traj.shift_x[t] -= weight * base_x;
        traj.shift_y[t] -= weight * base_y;
        traj.shift_angle[t] -= weight * base_angle;
    }
    return traj;
}

export std::vector<std::uint8_t> encode_trf(const trf_data& data, const trajectory& traj) {
    std::vector<std::uint8_t> out;
    out.reserve(trf_header_bytes + data.frame_ids.size() * (8 + 25 * trf_landmark_bytes));

    auto append = [&](std::span<const std::uint8_t> chunk) {
        out.insert(out.end(), chunk.begin(), chunk.end());
    };

    append(encode_trf_header(data.header));

    std::array<std::pair<std::int16_t, std::int16_t>, 25> grid{};
    std::size_t grid_index = 0;
    for (int iy = -2; iy <= 2; ++iy) {
        for (int ix = -2; ix <= 2; ++ix) {
            grid[grid_index++] = {
                static_cast<std::int16_t>(std::lround(data.center_x + ix * 0.5 * data.spread_x)),
                static_cast<std::int16_t>(std::lround(data.center_y + iy * 0.5 * data.spread_y))
            };
        }
    }

    double quantized_x = 0.0, quantized_y = 0.0, quantized_angle = 0.0;
    std::array<std::uint8_t, 25 * trf_landmark_bytes> raw_landmarks{};

    for (std::size_t t = 0; t < data.frame_ids.size(); ++t) {
        std::array<std::uint8_t, 8> frame_hdr{};
        std::int32_t count = data.has_motion[t] ? 25 : 0;
        write_le(frame_hdr, 0, data.frame_ids[t]);
        write_le(frame_hdr, 4, count);
        append(frame_hdr);
        if (count == 0) continue;

        double delta_x = traj.shift_x[t] - quantized_x;
        double delta_y = traj.shift_y[t] - quantized_y;
        double delta_angle = traj.shift_angle[t] - quantized_angle;

        std::array<trf_landmark, 25> landmarks{};
        double sum_vx = 0.0, sum_vy = 0.0;

        for (std::size_t i = 0; i < 25; ++i) {
            auto [gx, gy] = grid[i];
            double px = gx - data.center_x;
            double py = gy - data.center_y;
            auto vx = static_cast<std::int16_t>(std::clamp<long long>(std::llround(delta_x - delta_angle * py), -30000, 30000));
            auto vy = static_cast<std::int16_t>(std::clamp<long long>(std::llround(delta_y + delta_angle * px), -30000, 30000));
            landmarks[i] = trf_landmark{vx, vy, gx, gy, data.field_size, 0.90, 0.01};
            encode_trf_landmark(landmarks[i], raw_landmarks, i * trf_landmark_bytes);
            sum_vx += vx;
            sum_vy += vy;
        }

        double mean_vx = sum_vx / 25.0;
        double mean_vy = sum_vy / 25.0;
        double num = 0.0, den = 0.0;
        for (std::size_t i = 0; i < 25; ++i) {
            double px = grid[i].first - data.center_x;
            double py = grid[i].second - data.center_y;
            num += px * (landmarks[i].vy - mean_vy) - py * (landmarks[i].vx - mean_vx);
            den += px * px + py * py;
        }
        quantized_x += mean_vx;
        quantized_y += mean_vy;
        quantized_angle += (den > 100.0 ? num / den : 0.0);

        append(raw_landmarks);
    }
    return out;
}

export std::vector<std::uint8_t> encode_nudge(std::span<const double> nudge_x,
                                              std::span<const double> nudge_y,
                                              std::span<const double> nudge_angle) {
    std::uint32_t count = static_cast<std::uint32_t>(nudge_x.size());
    std::vector<std::uint8_t> out(8 + std::size_t(count) * 3 * sizeof(double));
    std::memcpy(out.data(), "NDG1", 4);
    write_le(out, 4, count);

    std::size_t pos = 8;
    for (auto channel : std::array<std::span<const double>, 3>{nudge_x, nudge_y, nudge_angle}) {
        for (std::size_t i = 0; i < count; ++i) {
            write_le(out, pos, i < channel.size() ? channel[i] : 0.0);
            pos += sizeof(double);
        }
    }
    return out;
}

export bool parse_nudge(std::span<const std::uint8_t> bytes,
                        std::size_t expected_count,
                        std::vector<double>& nudge_x,
                        std::vector<double>& nudge_y,
                        std::vector<double>& nudge_angle) {
    nudge_x.assign(expected_count, 0.0);
    nudge_y.assign(expected_count, 0.0);
    nudge_angle.assign(expected_count, 0.0);

    if (bytes.size() < 8 || std::memcmp(bytes.data(), "NDG1", 4) != 0) return false;
    std::uint32_t count = read_le<std::uint32_t>(bytes, 4);
    if (count != expected_count || bytes.size() < 8 + std::size_t(count) * 3 * sizeof(double)) return false;

    std::size_t pos = 8;
    std::array<std::reference_wrapper<std::vector<double>>, 3> channels{nudge_x, nudge_y, nudge_angle};
    for (auto channel : channels) {
        for (std::size_t i = 0; i < expected_count; ++i) {
            channel.get()[i] = read_le<double>(bytes, pos);
            pos += sizeof(double);
        }
    }
    return true;
}

// Pure-RAM block-matching motion tracker (for WebCodecs / WASM without FFmpeg vidstabdetect).
export class motion_tracker {
public:
    motion_tracker(int width, int height, int search_radius = 24)
        : width_(std::max(32, width)),
          height_(std::max(32, height)),
          radius_(std::clamp(search_radius, 4, std::max(4, std::min(width, height) / 6))) {}

    void push_luma(std::span<const std::uint8_t> luma) {
        std::size_t pixels = std::size_t(width_) * std::size_t(height_);
        if (luma.size() < pixels) return;

        frame_ids_.push_back(static_cast<std::int32_t>(frame_ids_.size()));

        if (prev_.empty()) {
            prev_.assign(luma.begin(), luma.begin() + std::ptrdiff_t(pixels));
            has_motion_.push_back(0);
            dx_.push_back(0.0);
            dy_.push_back(0.0);
            da_.push_back(0.0);
            return;
        }

        constexpr int blk = 16;
        constexpr int cols = 6;
        constexpr int rows = 4;
        const int x_min = radius_;
        const int y_min = radius_;
        const int x_max = width_ - radius_ - blk;
        const int y_max = height_ - radius_ - blk;
        const std::size_t stride_w = std::size_t(width_);

        landmarks_.clear();
        if (x_max > x_min && y_max > y_min) {
            auto block_sad = [&](int bx, int by, int sx, int sy, int step) noexcept {
                int sum = 0;
                for (int y = 0; y < blk; y += step) {
                    std::size_t r0 = std::size_t(by + y) * stride_w + std::size_t(bx);
                    std::size_t r1 = std::size_t(by + sy + y) * stride_w + std::size_t(bx + sx);
                    for (int x = 0; x < blk; x += step) {
                        sum += std::abs(int(prev_[r0 + std::size_t(x)]) - int(luma[r1 + std::size_t(x)]));
                    }
                }
                return sum;
            };

            for (int r = 0; r < rows; ++r) {
                int by = y_min + (y_max - y_min) * (r * 2 + 1) / (rows * 2);
                for (int c = 0; c < cols; ++c) {
                    int bx = x_min + (x_max - x_min) * (c * 2 + 1) / (cols * 2);

                    int lo = 255, hi = 0;
                    for (int y = 0; y < blk; y += 2) {
                        std::size_t row = std::size_t(by + y) * stride_w + std::size_t(bx);
                        for (int x = 0; x < blk; x += 2) {
                            int v = int(prev_[row + std::size_t(x)]);
                            lo = std::min(lo, v);
                            hi = std::max(hi, v);
                        }
                    }
                    int contrast = hi - lo;
                    if (contrast < 16) continue;

                    int best_sx = 0, best_sy = 0;
                    int best_sad = block_sad(bx, by, 0, 0, 2);
                    for (int sy = -radius_; sy <= radius_; sy += 2) {
                        for (int sx = -radius_; sx <= radius_; sx += 2) {
                            int sad = block_sad(bx, by, sx, sy, 2);
                            if (sad < best_sad) { best_sad = sad; best_sx = sx; best_sy = sy; }
                        }
                    }

                    int fine_sx = best_sx, fine_sy = best_sy;
                    int fine_sad = block_sad(bx, by, fine_sx, fine_sy, 1);
                    for (int sy = std::max(-radius_, best_sy - 2); sy <= std::min(radius_, best_sy + 2); ++sy) {
                        for (int sx = std::max(-radius_, best_sx - 2); sx <= std::min(radius_, best_sx + 2); ++sx) {
                            int sad = block_sad(bx, by, sx, sy, 1);
                            if (sad < fine_sad) { fine_sad = sad; fine_sx = sx; fine_sy = sy; }
                        }
                    }

                    landmarks_.push_back(trf_landmark{
                        static_cast<std::int16_t>(fine_sx),
                        static_cast<std::int16_t>(fine_sy),
                        static_cast<std::int16_t>(bx + blk / 2),
                        static_cast<std::int16_t>(by + blk / 2),
                        static_cast<std::int16_t>(blk),
                        double(contrast) / 255.0,
                        double(fine_sad) / (double(blk * blk) * 255.0)
                    });
                }
            }
        }

        has_motion_.push_back(landmarks_.empty() ? 0 : 1);
        auto [fdx, fdy, fda] = estimate_rigid_motion(landmarks_, scratch_);
        dx_.push_back(fdx);
        dy_.push_back(fdy);
        da_.push_back(fda);
        std::copy_n(luma.begin(), pixels, prev_.begin());
    }

    void push_rgba(std::span<const std::uint8_t> rgba) {
        std::size_t pixels = std::size_t(width_) * std::size_t(height_);
        if (rgba.size() < pixels * 4) return;
        luma_scratch_.resize(pixels);
        for (std::size_t i = 0; i < pixels; ++i) {
            luma_scratch_[i] = static_cast<std::uint8_t>(
                (77u * rgba[i * 4] + 150u * rgba[i * 4 + 1] + 29u * rgba[i * 4 + 2]) >> 8);
        }
        push_luma(luma_scratch_);
    }

    trf_data finish() const {
        trf_data data;
        data.frame_width = width_;
        data.frame_height = height_;
        data.center_x = 0.5 * width_;
        data.center_y = 0.5 * height_;
        data.spread_x = std::max(100.0, 0.42 * width_);
        data.spread_y = std::max(100.0, 0.42 * height_);
        data.field_size = 16;
        data.frame_ids = frame_ids_;
        data.has_motion = has_motion_;
        std::vector<double> dx = dx_, dy = dy_, da = da_;
        finalize_motion_path(data, dx, dy, da);
        return data;
    }

private:
    int width_ = 0;
    int height_ = 0;
    int radius_ = 24;
    std::vector<std::uint8_t> prev_;
    std::vector<std::uint8_t> luma_scratch_;
    std::vector<trf_landmark> landmarks_;
    motion_scratch scratch_;
    std::vector<std::int32_t> frame_ids_;
    std::vector<std::uint8_t> has_motion_;
    std::vector<double> dx_;
    std::vector<double> dy_;
    std::vector<double> da_;
};
