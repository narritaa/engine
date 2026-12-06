export module media.gimbal;

import std;
import core.text;
import core.system;
import media.project;

export struct trf_header {
    std::array<char, 4> magic{'T', 'R', 'F', '1'};
    std::int32_t accuracy = 15;
    std::int32_t shakiness = 10;
    std::int32_t step_size = 6;
    double threshold = 0.0;
};

export struct gimbal_settings {
    int radius = 55;
    double max_shift = 170.0;
    double max_angle = 0.08;
    double strength = 1.0;
    double zoom = 14.0;

    std::string cache_key() const {
        return std::format("{}|{}|{}|{}|{}",
                           radius,
                           format_number(max_shift, 1),
                           format_number(max_angle, 3),
                           format_number(strength, 2),
                           format_number(zoom, 1));
    }
};

export gimbal_settings default_gimbal_settings(const engine_defaults& d) {
    return gimbal_settings{d.gimbal_radius, d.gimbal_shift, d.gimbal_angle, d.gimbal_strength, d.gimbal_zoom};
}

export struct trf_data {
    bool valid = false;
    trf_header header;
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

export struct motion_window {
    double window_start = 0.0;
    double window_end = 0.0;
    double pre_pad = 0.0;
    double keep_duration = 0.0;
    double decode_start = 0.0;
    double decode_duration = 0.0;
    std::string key;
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

constexpr std::size_t header_bytes = 24;
constexpr std::size_t landmark_bytes = 26;
constexpr std::int32_t maximum_landmarks = 100000;

trf_header decode_header(const char* raw) noexcept {
    trf_header h;
    std::memcpy(h.magic.data(), raw, 4);
    h.accuracy = read_le<std::int32_t>(raw + 4);
    h.shakiness = read_le<std::int32_t>(raw + 8);
    h.step_size = read_le<std::int32_t>(raw + 12);
    h.threshold = read_le<double>(raw + 16);
    return h;
}

std::array<char, header_bytes> encode_header(const trf_header& h) noexcept {
    std::array<char, header_bytes> raw{};
    std::memcpy(raw.data(), h.magic.data(), 4);
    write_le(raw.data() + 4, h.accuracy);
    write_le(raw.data() + 8, h.shakiness);
    write_le(raw.data() + 12, h.step_size);
    write_le(raw.data() + 16, h.threshold);
    return raw;
}

trf_landmark decode_landmark(const char* raw) noexcept {
    return trf_landmark{
        read_le<std::int16_t>(raw + 0),
        read_le<std::int16_t>(raw + 2),
        read_le<std::int16_t>(raw + 4),
        read_le<std::int16_t>(raw + 6),
        read_le<std::int16_t>(raw + 8),
        read_le<double>(raw + 10),
        read_le<double>(raw + 18)
    };
}

void encode_landmark(const trf_landmark& lm, char* raw) noexcept {
    write_le(raw + 0, lm.vx);
    write_le(raw + 2, lm.vy);
    write_le(raw + 4, lm.fx);
    write_le(raw + 6, lm.fy);
    write_le(raw + 8, lm.field_size);
    write_le(raw + 10, lm.contrast);
    write_le(raw + 18, lm.match);
}

double median_inplace(std::span<double> values) {
    if (values.empty()) return 0.0;
    std::size_t mid = values.size() / 2;
    std::nth_element(values.begin(), values.begin() + std::ptrdiff_t(mid), values.end());
    if (values.size() & 1) return values[mid];
    double lower = *std::max_element(values.begin(), values.begin() + std::ptrdiff_t(mid));
    return 0.5 * (values[mid] + lower);
}

double median5(double a, double b, double c, double d, double e) noexcept {
    auto order = [](double& x, double& y) { if (x > y) std::swap(x, y); };
    order(a, b);
    order(c, d);
    if (a > c) { std::swap(a, c); std::swap(b, d); }
    a = e;
    order(a, b);
    if (a > c) { std::swap(a, c); std::swap(b, d); }
    return std::min(b, c);
}

void convolve_reflected(const std::vector<double>& src,
                        const std::vector<double>& kernel,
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

    if (count <= 2 * radius + 1) {
        for (int i = 0; i < count; ++i) {
            double sum = 0.0;
            for (int k = -radius; k <= radius; ++k) {
                sum += kernel[std::size_t(k + radius)] * sample(i + k);
            }
            dst[std::size_t(i)] = sum;
        }
        return;
    }

    for (int i = 0; i < radius; ++i) {
        double sum = 0.0;
        for (int k = -radius; k <= radius; ++k) {
            sum += kernel[std::size_t(k + radius)] * sample(i + k);
        }
        dst[std::size_t(i)] = sum;
    }

    const int interior_end = count - radius;
    const double* src_ptr = src.data();
    const double* ker_ptr = kernel.data();
    for (int i = radius; i < interior_end; ++i) {
        const double* win = src_ptr + (i - radius);
        double sum = 0.0;
        for (int j = 0; j <= 2 * radius; ++j) {
            sum += ker_ptr[j] * win[j];
        }
        dst[std::size_t(i)] = sum;
    }

    for (int i = interior_end; i < count; ++i) {
        double sum = 0.0;
        for (int k = -radius; k <= radius; ++k) {
            sum += kernel[std::size_t(k + radius)] * sample(i + k);
        }
        dst[std::size_t(i)] = sum;
    }
}

std::vector<double> smooth_zero_phase(const std::vector<double>& signal, int radius) {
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
        kernel1[idx] = denom > 1e-12
            ? gauss[idx] * (m4 - m2 * double(k * k)) / denom
            : gauss[idx] / m0;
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

template <class ReadFn, class SkipFn>
result<trf_data> read_trf_stream(ReadFn&& read_exact,
                                 SkipFn&& skip_bytes,
                                 std::string_view label,
                                 int frame_width,
                                 int frame_height) {
    std::array<char, header_bytes> raw_header{};
    if (!read_exact(raw_header.data(), raw_header.size())) {
        return fail("Invalid TRF header: {}", label);
    }

    trf_data data;
    data.header = decode_header(raw_header.data());
    if (std::memcmp(data.header.magic.data(), "TRF1", 4) != 0) {
        return fail("Unsupported TRF magic: {}", label);
    }

    double min_x = 1e9, max_x = -1e9, min_y = 1e9, max_y = -1e9;
    std::vector<double> field_sizes;
    field_sizes.reserve(200);

    // Reusable per-frame scratch buffers (no vector<vector<trf_landmark>> retained in RAM).
    std::vector<char> frame_buffer;
    std::vector<trf_landmark> landmarks;
    std::vector<double> vx_list, vy_list, residuals;
    std::vector<std::size_t> inliers;

    std::vector<double> dx;
    std::vector<double> dy;
    std::vector<double> da;

    char frame_hdr[8]{};
    while (read_exact(frame_hdr, sizeof(frame_hdr))) {
        std::int32_t frame_id = read_le<std::int32_t>(frame_hdr);
        std::int32_t count = read_le<std::int32_t>(frame_hdr + 4);
        if (count < 0) break;

        std::int32_t take = std::min(count, maximum_landmarks);
        landmarks.clear();

        if (take > 0) {
            frame_buffer.resize(std::size_t(take) * landmark_bytes);
            if (!read_exact(frame_buffer.data(), frame_buffer.size())) break;
            landmarks.reserve(std::size_t(take));
            for (std::int32_t i = 0; i < take; ++i) {
                auto lm = decode_landmark(frame_buffer.data() + std::size_t(i) * landmark_bytes);
                min_x = std::min<double>(min_x, lm.fx);
                max_x = std::max<double>(max_x, lm.fx);
                min_y = std::min<double>(min_y, lm.fy);
                max_y = std::max<double>(max_y, lm.fy);
                landmarks.push_back(lm);
            }
        }
        if (count > take) {
            if (!skip_bytes(std::size_t(count - take) * landmark_bytes)) break;
        }

        if (!landmarks.empty() && field_sizes.size() < 200) {
            field_sizes.push_back(landmarks[0].field_size);
        }
        data.frame_ids.push_back(frame_id);
        data.has_motion.push_back(landmarks.empty() ? 0 : 1);

        double fdx = 0.0, fdy = 0.0, fda = 0.0;
        if (!landmarks.empty()) {
            vx_list.clear();
            vy_list.clear();
            residuals.clear();
            inliers.clear();

            for (const auto& lm : landmarks) {
                vx_list.push_back(lm.vx);
                vy_list.push_back(lm.vy);
            }
            double med_vx = median_inplace(vx_list);
            double med_vy = median_inplace(vy_list);

            for (const auto& lm : landmarks) {
                residuals.push_back(std::hypot(lm.vx - med_vx, lm.vy - med_vy));
            }
            double inlier_limit = std::max(3.5, 2.5 * 1.4826 * median_inplace(residuals));

            double wsum = 0.0, mx = 0.0, my = 0.0, mvx = 0.0, mvy = 0.0;
            for (std::size_t i = 0; i < landmarks.size(); ++i) {
                double res = std::hypot(landmarks[i].vx - med_vx, landmarks[i].vy - med_vy);
                if (res <= inlier_limit) {
                    inliers.push_back(i);
                    double w = std::max(0.05, landmarks[i].contrast) / (1.0 + std::max(0.0, landmarks[i].match));
                    wsum += w;
                    mx += w * landmarks[i].fx;
                    my += w * landmarks[i].fy;
                    mvx += w * landmarks[i].vx;
                    mvy += w * landmarks[i].vy;
                }
            }

            if (inliers.size() < 4 || wsum <= 1e-9) {
                fdx = med_vx;
                fdy = med_vy;
            } else {
                mx /= wsum;
                my /= wsum;
                mvx /= wsum;
                mvy /= wsum;

                double num = 0.0, den = 0.0;
                for (std::size_t i : inliers) {
                    double w = std::max(0.05, landmarks[i].contrast) / (1.0 + std::max(0.0, landmarks[i].match));
                    double px = landmarks[i].fx - mx;
                    double py = landmarks[i].fy - my;
                    num += w * (px * (landmarks[i].vy - mvy) - py * (landmarks[i].vx - mvx));
                    den += w * (px * px + py * py);
                }

                fda = std::clamp(den > 100.0 ? num / den : 0.0, -0.10, 0.10);
                // Center offset (-fda * center_y, +fda * center_x) is applied once center is finalized.
                fdx = mvx + fda * my;
                fdy = mvy - fda * mx;
            }
        }
        dx.push_back(fdx);
        dy.push_back(fdy);
        da.push_back(fda);
    }

    std::size_t frame_count = data.frame_ids.size();
    data.x.assign(frame_count, 0.0);
    data.y.assign(frame_count, 0.0);
    data.angle.assign(frame_count, 0.0);
    if (frame_count < 3 || (frame_width <= 0 && (max_x <= min_x || max_y <= min_y))) {
        return data;
    }

    if (frame_width > 0 && frame_height > 0) {
        data.center_x = 0.5 * frame_width;
        data.center_y = 0.5 * frame_height;
        data.spread_x = std::max(100.0, 0.42 * frame_width);
        data.spread_y = std::max(100.0, 0.42 * frame_height);
    } else {
        data.center_x = 0.5 * (min_x + max_x);
        data.center_y = 0.5 * (min_y + max_y);
        data.spread_x = std::max(100.0, 0.42 * (max_x - min_x));
        data.spread_y = std::max(100.0, 0.42 * (max_y - min_y));
    }
    data.field_size = field_sizes.empty()
        ? 32
        : static_cast<std::int16_t>(std::clamp<long long>(std::llround(median_inplace(field_sizes)), 16, 256));

    for (std::size_t t = 0; t < frame_count; ++t) {
        if (da[t] != 0.0) {
            dx[t] -= da[t] * data.center_y;
            dy[t] += da[t] * data.center_x;
        }
    }

    for (std::size_t t = 2; t + 2 < frame_count; ++t) {
        double mx = median5(dx[t - 2], dx[t - 1], dx[t], dx[t + 1], dx[t + 2]);
        double my = median5(dy[t - 2], dy[t - 1], dy[t], dy[t + 1], dy[t + 2]);
        double ma = median5(da[t - 2], da[t - 1], da[t], da[t + 1], da[t + 2]);
        if (std::abs(dx[t] - mx) > 45.0) dx[t] = mx;
        if (std::abs(dy[t] - my) > 45.0) dy[t] = my;
        if (std::abs(da[t] - ma) > 0.05) da[t] = ma;
    }

    for (std::size_t t = 1; t < frame_count; ++t) {
        data.x[t] = data.x[t - 1] + dx[t];
        data.y[t] = data.y[t - 1] + dy[t];
        data.angle[t] = data.angle[t - 1] + da[t];
    }

    data.valid = true;
    return data;
}

export result<trf_data> parse_trf(std::span<const std::uint8_t> bytes,
                                  int frame_width = 0,
                                  int frame_height = 0) {
    std::size_t offset = 0;
    auto read_exact = [&](char* dst, std::size_t n) -> bool {
        if (n > bytes.size() - offset) return false;
        std::memcpy(dst, bytes.data() + offset, n);
        offset += n;
        return true;
    };
    auto skip_bytes = [&](std::size_t n) -> bool {
        if (n > bytes.size() - offset) return false;
        offset += n;
        return true;
    };
    return read_trf_stream(read_exact, skip_bytes, "memory", frame_width, frame_height);
}

export result<trf_data> load_trf(const std::filesystem::path& file_path,
                                 int frame_width = 0,
                                 int frame_height = 0) {
    std::ifstream stream(file_path, std::ios::binary);
    if (!stream) return fail("Open TRF failed: {}", filesystem::utf8(file_path));

    auto read_exact = [&](char* dst, std::size_t n) -> bool {
        return static_cast<bool>(stream.read(dst, std::streamsize(n)));
    };
    auto skip_bytes = [&](std::size_t n) -> bool {
        return static_cast<bool>(stream.seekg(std::streamoff(n), std::ios::cur));
    };
    return read_trf_stream(read_exact, skip_bytes, filesystem::utf8(file_path), frame_width, frame_height);
}

export trajectory solve_trajectory(const trf_data& data,
                                   const gimbal_settings& settings,
                                   const std::vector<double>* nudge_x = nullptr,
                                   const std::vector<double>* nudge_y = nullptr,
                                   const std::vector<double>* nudge_angle = nullptr) {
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
        double ox = (nudge_x && t < nudge_x->size()) ? (*nudge_x)[t] : 0.0;
        double oy = (nudge_y && t < nudge_y->size()) ? (*nudge_y)[t] : 0.0;
        double oa = (nudge_angle && t < nudge_angle->size()) ? (*nudge_angle)[t] : 0.0;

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

template <class WriteFn>
void write_trf_stream(const trf_data& data, const trajectory& traj, WriteFn&& write_bytes) {
    auto raw_header = encode_header(data.header);
    write_bytes(raw_header.data(), raw_header.size());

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

    double quantized_x = 0.0;
    double quantized_y = 0.0;
    double quantized_angle = 0.0;
    std::array<char, 25 * landmark_bytes> raw_landmarks{};

    for (std::size_t t = 0; t < data.frame_ids.size(); ++t) {
        char frame_hdr[8]{};
        std::int32_t count = data.has_motion[t] ? 25 : 0;
        write_le(frame_hdr, data.frame_ids[t]);
        write_le(frame_hdr + 4, count);
        write_bytes(frame_hdr, sizeof(frame_hdr));
        if (count == 0) continue;

        double delta_x = traj.shift_x[t] - quantized_x;
        double delta_y = traj.shift_y[t] - quantized_y;
        double delta_angle = traj.shift_angle[t] - quantized_angle;

        std::array<trf_landmark, 25> landmarks{};
        double sum_vx = 0.0;
        double sum_vy = 0.0;

        for (std::size_t i = 0; i < 25; ++i) {
            auto [gx, gy] = grid[i];
            double px = gx - data.center_x;
            double py = gy - data.center_y;
            auto vx = static_cast<std::int16_t>(std::clamp<long long>(std::llround(delta_x - delta_angle * py), -30000, 30000));
            auto vy = static_cast<std::int16_t>(std::clamp<long long>(std::llround(delta_y + delta_angle * px), -30000, 30000));
            landmarks[i] = trf_landmark{vx, vy, gx, gy, data.field_size, 0.90, 0.01};
            encode_landmark(landmarks[i], raw_landmarks.data() + i * landmark_bytes);
            sum_vx += vx;
            sum_vy += vy;
        }

        double mean_vx = sum_vx / 25.0;
        double mean_vy = sum_vy / 25.0;
        double num = 0.0;
        double den = 0.0;
        for (std::size_t i = 0; i < 25; ++i) {
            double px = grid[i].first - data.center_x;
            double py = grid[i].second - data.center_y;
            num += px * (landmarks[i].vy - mean_vy) - py * (landmarks[i].vx - mean_vx);
            den += px * px + py * py;
        }
        quantized_x += mean_vx;
        quantized_y += mean_vy;
        quantized_angle += (den > 100.0 ? num / den : 0.0);

        write_bytes(raw_landmarks.data(), raw_landmarks.size());
    }
}

export std::vector<std::uint8_t> encode_trf(const trf_data& data, const trajectory& traj) {
    std::vector<std::uint8_t> out;
    out.reserve(header_bytes + data.frame_ids.size() * (8 + 25 * landmark_bytes));
    write_trf_stream(data, traj, [&](const char* ptr, std::size_t n) {
        const auto* bytes = reinterpret_cast<const std::uint8_t*>(ptr);
        out.insert(out.end(), bytes, bytes + n);
    });
    return out;
}

export status save_trf(const trf_data& data,
                       const trajectory& traj,
                       const std::filesystem::path& output_path) {
    std::error_code error;
    if (output_path.has_parent_path()) std::filesystem::create_directories(output_path.parent_path(), error);

    auto staging = temp_path(output_path);
    {
        std::ofstream stream(staging, std::ios::binary | std::ios::trunc);
        if (!stream) return fail("Write TRF failed: {}", filesystem::utf8(output_path));

        write_trf_stream(data, traj, [&](const char* ptr, std::size_t n) {
            stream.write(ptr, std::streamsize(n));
        });
        stream.flush();
        if (!stream.good()) {
            stream.close();
            std::filesystem::remove(staging, error);
            return fail("Flush TRF failed: {}", filesystem::utf8(output_path));
        }
    }
    return filesystem::replace(staging, output_path);
}

export std::vector<std::uint8_t> encode_nudge(const std::vector<double>& nudge_x,
                                              const std::vector<double>& nudge_y,
                                              const std::vector<double>& nudge_angle) {
    std::uint32_t count = static_cast<std::uint32_t>(nudge_x.size());
    std::vector<std::uint8_t> out(8 + std::size_t(count) * 3 * sizeof(double));
    std::memcpy(out.data(), "NDG1", 4);
    write_le(out.data() + 4, count);

    std::size_t pos = 8;
    for (const auto* vec : {&nudge_x, &nudge_y, &nudge_angle}) {
        for (std::size_t i = 0; i < count; ++i) {
            write_le(out.data() + pos, (*vec)[i]);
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
    std::uint32_t count = read_le<std::uint32_t>(bytes.data() + 4);
    if (count != expected_count) return false;
    if (bytes.size() < 8 + std::size_t(count) * 3 * sizeof(double)) return false;

    std::size_t pos = 8;
    for (auto* vec : {&nudge_x, &nudge_y, &nudge_angle}) {
        for (std::size_t i = 0; i < expected_count; ++i) {
            (*vec)[i] = read_le<double>(bytes.data() + pos);
            pos += sizeof(double);
        }
    }
    return true;
}

export status save_nudge(const std::filesystem::path& file_path,
                         const std::vector<double>& nudge_x,
                         const std::vector<double>& nudge_y,
                         const std::vector<double>& nudge_angle) {
    bool has_nonzero = false;
    for (std::size_t i = 0; i < nudge_x.size(); ++i) {
        if (nudge_x[i] != 0.0 || nudge_y[i] != 0.0 || nudge_angle[i] != 0.0) {
            has_nonzero = true;
            break;
        }
    }

    std::error_code error;
    if (!has_nonzero) {
        std::filesystem::remove(file_path, error);
        return {};
    }

    if (file_path.has_parent_path()) std::filesystem::create_directories(file_path.parent_path(), error);
    auto encoded = encode_nudge(nudge_x, nudge_y, nudge_angle);
    auto staging = temp_path(file_path);
    {
        std::ofstream stream(staging, std::ios::binary | std::ios::trunc);
        if (!stream) return fail("Write nudge failed: {}", filesystem::utf8(file_path));
        stream.write(reinterpret_cast<const char*>(encoded.data()), std::streamsize(encoded.size()));
        stream.flush();
        if (!stream.good()) {
            stream.close();
            std::filesystem::remove(staging, error);
            return fail("Flush nudge failed: {}", filesystem::utf8(file_path));
        }
    }
    return filesystem::replace(staging, file_path);
}

export bool load_nudge(const std::filesystem::path& file_path,
                       std::size_t expected_count,
                       std::vector<double>& nudge_x,
                       std::vector<double>& nudge_y,
                       std::vector<double>& nudge_angle) {
    nudge_x.assign(expected_count, 0.0);
    nudge_y.assign(expected_count, 0.0);
    nudge_angle.assign(expected_count, 0.0);

    std::ifstream stream(file_path, std::ios::binary);
    if (!stream) return false;

    std::vector<std::uint8_t> bytes((std::istreambuf_iterator<char>(stream)), {});
    if (stream.bad()) return false;
    return parse_nudge(bytes, expected_count, nudge_x, nudge_y, nudge_angle);
}

export motion_window compute_motion_window(const workspace& ws,
                                           const std::filesystem::path& source,
                                           double start_time,
                                           double end_time,
                                           double source_duration) {
    const auto& d = ws.defaults;
    double win_start = std::max(0.0, std::round((start_time - d.motion_margin) * 100.0) / 100.0);
    double win_end = std::min(source_duration, std::round((end_time + d.motion_margin) * 100.0) / 100.0);
    double pre_pad = std::min(d.motion_pad, win_start);
    double post_pad = std::min(d.motion_pad, std::max(0.0, source_duration - win_end));
    double keep_duration = std::max(0.1, win_end - win_start);

    bool default_detect = (d.fps == 30 && d.vidstab_shakiness == 10 &&
                           d.vidstab_accuracy == 15 && d.vidstab_stepsize == 6 &&
                           std::abs(d.motion_pad - 1.0) < 1e-6);
    std::string detect_tag = default_detect
        ? ""
        : std::format("|fps={}|vs={}:{}:{}|pad={}",
                      d.fps, d.vidstab_shakiness, d.vidstab_accuracy, d.vidstab_stepsize,
                      format_number(d.motion_pad, 2));

    return motion_window{
        win_start,
        win_end,
        pre_pad,
        keep_duration,
        std::max(0.0, win_start - pre_pad),
        keep_duration + pre_pad + post_pad,
        hash12(std::format("{}|{}|{}{}", ws.media_key(source), format_number(win_start, 2), format_number(win_end, 2), detect_tag))
    };
}

export result<motion_window> compute_motion_window(const workspace& ws,
                                                   const std::filesystem::path& source,
                                                   double start_time,
                                                   double end_time) {
    auto duration = probe_duration(source);
    if (!duration) return fail(std::move(duration.error()));
    return compute_motion_window(ws, source, start_time, end_time, *duration);
}

export result<std::filesystem::path> ensure_raw_trf(const workspace& ws,
                                                    const std::filesystem::path& source,
                                                    const motion_window& window) {
    auto output_path = ws.trf_raw_directory / ("w_" + window.key + ".trf");
    auto fp_path = ws.trf_raw_directory / ("w_" + window.key + ".fp");
    std::string source_fp = file_fingerprint(source);

    if (valid_file(output_path, 500)) {
        if (auto saved_fp = read_text(fp_path); saved_fp) {
            if (trim(*saved_fp) == source_fp) return output_path;
        } else {
            std::error_code src_err, trf_err;
            auto src_time = std::filesystem::last_write_time(source, src_err);
            auto trf_time = std::filesystem::last_write_time(output_path, trf_err);
            if (!src_err && !trf_err && src_time <= trf_time) {
                (void)write_text(fp_path, source_fp);
                return output_path;
            }
        }
    }

    const auto& d = ws.defaults;
    auto staging = temp_path(output_path);
    auto cmd = ffmpeg_base(d.threads_detect);
    cmd.insert(cmd.end(), {
        "-ss", format_number(window.decode_start),
        "-t", format_number(window.decode_duration),
        "-i", filesystem::utf8(source),
        "-vf", std::format("fps={},vidstabdetect=shakiness={}:accuracy={}:stepsize={}:result={}",
                           d.fps, d.vidstab_shakiness, d.vidstab_accuracy, d.vidstab_stepsize,
                           escape_filter(filesystem::utf8(staging.filename()))),
        "-f", "null", "-"
    });

    auto st = run_checked(cmd, ws.trf_raw_directory, "detect");
    if (!st) return fail(std::move(st.error()));

    auto moved = filesystem::replace(staging, output_path);
    if (!moved) return fail(std::move(moved.error()));
    (void)write_text(fp_path, source_fp);
    return output_path;
}

export result<gimbal_settings> parse_gimbal_settings(std::string_view content,
                                                     gimbal_settings defaults = {}) {
    auto values = parse_key_values(content);
    if (auto it = values.find("radius"); it != values.end()) {
        auto parsed = parse_number<int>(it->second, "gimbal radius");
        if (!parsed) return fail(std::move(parsed.error()));
        defaults.radius = *parsed;
    }
    if (auto it = values.find("shift"); it != values.end()) {
        auto parsed = parse_number<double>(it->second, "gimbal shift");
        if (!parsed) return fail(std::move(parsed.error()));
        defaults.max_shift = *parsed;
    }
    if (auto it = values.find("angle"); it != values.end()) {
        auto parsed = parse_number<double>(it->second, "gimbal angle");
        if (!parsed) return fail(std::move(parsed.error()));
        defaults.max_angle = *parsed;
    }
    if (auto it = values.find("strength"); it != values.end()) {
        auto parsed = parse_number<double>(it->second, "gimbal strength");
        if (!parsed) return fail(std::move(parsed.error()));
        defaults.strength = *parsed;
    }
    if (auto it = values.find("zoom"); it != values.end()) {
        auto parsed = parse_number<double>(it->second, "gimbal zoom");
        if (!parsed) return fail(std::move(parsed.error()));
        defaults.zoom = *parsed;
    }
    return defaults;
}

export result<gimbal_settings> load_gimbal_settings(const std::filesystem::path& file_path,
                                                    gimbal_settings defaults = {}) {
    std::error_code error;
    if (!std::filesystem::is_regular_file(file_path, error)) return defaults;
    auto content = read_text(file_path);
    if (!content) return fail(std::move(content.error()));
    return parse_gimbal_settings(*content, defaults);
}
