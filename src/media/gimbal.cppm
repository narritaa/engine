export module media.gimbal;

import std;
import core.text;
import core.system;
import media.project;

export struct TrfHeader {
    std::array<char, 4> magic{'T', 'R', 'F', '1'};
    std::int32_t accuracy = 15;
    std::int32_t shakiness = 10;
    std::int32_t step_size = 6;
    double threshold = 0.0;
};

export struct GimbalSettings {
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

export GimbalSettings default_gimbal_settings(const EngineDefaults& d) {
    return GimbalSettings{d.gimbal_radius, d.gimbal_shift, d.gimbal_angle, d.gimbal_strength, d.gimbal_zoom};
}

export struct TrfData {
    bool valid = false;
    TrfHeader header;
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

export struct Trajectory {
    std::vector<double> shift_x;
    std::vector<double> shift_y;
    std::vector<double> shift_angle;
};

export struct MotionWindow {
    double window_start = 0.0;
    double window_end = 0.0;
    double pre_pad = 0.0;
    double keep_duration = 0.0;
    double decode_start = 0.0;
    double decode_duration = 0.0;
    std::string key;
};

struct TrfLandmark {
    std::int16_t vx = 0;
    std::int16_t vy = 0;
    std::int16_t fx = 0;
    std::int16_t fy = 0;
    std::int16_t field_size = 32;
    double contrast = 0.0;
    double match = 0.0;
};

constexpr std::size_t HeaderBytes = 24;
constexpr std::size_t LandmarkBytes = 26;
constexpr std::int32_t MaximumLandmarks = 100000;

TrfHeader decode_header(const std::array<char, HeaderBytes>& raw) {
    TrfHeader header;
    std::memcpy(header.magic.data(), raw.data(), 4);
    std::memcpy(&header.accuracy, raw.data() + 4, 4);
    std::memcpy(&header.shakiness, raw.data() + 8, 4);
    std::memcpy(&header.step_size, raw.data() + 12, 4);
    std::memcpy(&header.threshold, raw.data() + 16, 8);
    return header;
}

std::array<char, HeaderBytes> encode_header(const TrfHeader& header) {
    std::array<char, HeaderBytes> raw{};
    std::memcpy(raw.data(), header.magic.data(), 4);
    std::memcpy(raw.data() + 4, &header.accuracy, 4);
    std::memcpy(raw.data() + 8, &header.shakiness, 4);
    std::memcpy(raw.data() + 12, &header.step_size, 4);
    std::memcpy(raw.data() + 16, &header.threshold, 8);
    return raw;
}

TrfLandmark decode_landmark(const char* raw) {
    TrfLandmark landmark;
    std::memcpy(&landmark.vx, raw + 0, 2);
    std::memcpy(&landmark.vy, raw + 2, 2);
    std::memcpy(&landmark.fx, raw + 4, 2);
    std::memcpy(&landmark.fy, raw + 6, 2);
    std::memcpy(&landmark.field_size, raw + 8, 2);
    std::memcpy(&landmark.contrast, raw + 10, 8);
    std::memcpy(&landmark.match, raw + 18, 8);
    return landmark;
}

void encode_landmark(const TrfLandmark& landmark, char* raw) {
    std::memcpy(raw + 0, &landmark.vx, 2);
    std::memcpy(raw + 2, &landmark.vy, 2);
    std::memcpy(raw + 4, &landmark.fx, 2);
    std::memcpy(raw + 6, &landmark.fy, 2);
    std::memcpy(raw + 8, &landmark.field_size, 2);
    std::memcpy(raw + 10, &landmark.contrast, 8);
    std::memcpy(raw + 18, &landmark.match, 8);
}

double median(std::vector<double> values) {
    if (values.empty()) return 0.0;
    std::size_t middle = values.size() / 2;
    std::nth_element(values.begin(), values.begin() + std::ptrdiff_t(middle), values.end());
    if (values.size() & 1) return values[middle];
    double lower = *std::max_element(values.begin(), values.begin() + std::ptrdiff_t(middle));
    return 0.5 * (values[middle] + lower);
}

std::vector<double> smooth_zero_phase(const std::vector<double>& signal, int radius) {
    int count = int(signal.size());
    if (count <= 2 || radius <= 1) return signal;

    double sigma1 = std::max(1.0, radius * 0.52);
    double inv1 = 0.5 / (sigma1 * sigma1);
    double moment0 = 0.0;
    double moment2 = 0.0;
    double moment4 = 0.0;
    std::vector<double> gauss(std::size_t(2 * radius + 1));
    std::vector<double> kernel1(std::size_t(2 * radius + 1));

    for (int k = -radius; k <= radius; ++k) {
        double weight = std::exp(-double(k * k) * inv1);
        double k2 = double(k * k);
        gauss[std::size_t(k + radius)] = weight;
        moment0 += weight;
        moment2 += weight * k2;
        moment4 += weight * k2 * k2;
    }

    double denominator = moment0 * moment4 - moment2 * moment2;
    for (int k = -radius; k <= radius; ++k) {
        std::size_t index = std::size_t(k + radius);
        kernel1[index] = denominator > 1e-12
            ? gauss[index] * (moment4 - moment2 * double(k * k)) / denominator
            : gauss[index] / moment0;
    }

    auto sample_reflected = [&](const std::vector<double>& series, int index) {
        if (index < 0) return 2.0 * series[0] - series[std::size_t(std::min(count - 1, -index))];
        if (index >= count) {
            return 2.0 * series[std::size_t(count - 1)] -
                   series[std::size_t(std::max(0, 2 * (count - 1) - index))];
        }
        return series[std::size_t(index)];
    };

    std::vector<double> pass1(std::size_t(count), 0.0);
    for (int i = 0; i < count; ++i) {
        double sum = 0.0;
        for (int k = -radius; k <= radius; ++k) {
            sum += kernel1[std::size_t(k + radius)] * sample_reflected(signal, i + k);
        }
        pass1[std::size_t(i)] = sum;
    }

    int radius2 = std::max(2, radius / 2);
    double sigma2 = std::max(1.0, radius2 * 0.5);
    double inv2 = 0.5 / (sigma2 * sigma2);
    double weight_sum = 0.0;
    std::vector<double> kernel2(std::size_t(2 * radius2 + 1));
    for (int k = -radius2; k <= radius2; ++k) {
        double weight = std::exp(-double(k * k) * inv2);
        kernel2[std::size_t(k + radius2)] = weight;
        weight_sum += weight;
    }
    for (double& weight : kernel2) weight /= weight_sum;

    std::vector<double> output(std::size_t(count), 0.0);
    for (int i = 0; i < count; ++i) {
        double sum = 0.0;
        for (int k = -radius2; k <= radius2; ++k) {
            sum += kernel2[std::size_t(k + radius2)] * sample_reflected(pass1, i + k);
        }
        output[std::size_t(i)] = sum;
    }
    return output;
}

export Result<TrfData> load_trf(const std::filesystem::path& path,
                                int frame_width = 0,
                                int frame_height = 0) {
    std::ifstream stream(path, std::ios::binary);
    if (!stream) return fail("Open TRF failed: " + to_utf8(path));

    std::array<char, HeaderBytes> raw_header{};
    if (!stream.read(raw_header.data(), std::streamsize(raw_header.size()))) {
        return fail("Invalid TRF header: " + to_utf8(path));
    }

    TrfData data;
    data.header = decode_header(raw_header);
    if (std::memcmp(data.header.magic.data(), "TRF1", 4) != 0) {
        return fail("Unsupported TRF magic: " + to_utf8(path));
    }

    std::vector<std::vector<TrfLandmark>> frames;
    std::vector<char> frame_buffer;
    double min_x = 1e9, max_x = -1e9, min_y = 1e9, max_y = -1e9;
    std::vector<double> field_sizes;

    for (std::int32_t frame_id = 0, count = 0;
         stream.read(reinterpret_cast<char*>(&frame_id), 4) &&
         stream.read(reinterpret_cast<char*>(&count), 4);) {
        if (count < 0) break;
        std::int32_t take = std::min(count, MaximumLandmarks);
        std::vector<TrfLandmark> landmarks;
        landmarks.reserve(std::size_t(take));

        if (take > 0) {
            frame_buffer.resize(std::size_t(take) * LandmarkBytes);
            if (!stream.read(frame_buffer.data(), std::streamsize(frame_buffer.size()))) break;
            for (std::int32_t i = 0; i < take; ++i) {
                auto landmark = decode_landmark(frame_buffer.data() + std::size_t(i) * LandmarkBytes);
                min_x = std::min<double>(min_x, landmark.fx);
                max_x = std::max<double>(max_x, landmark.fx);
                min_y = std::min<double>(min_y, landmark.fy);
                max_y = std::max<double>(max_y, landmark.fy);
                landmarks.push_back(landmark);
            }
        }
        if (count > take) {
            stream.seekg(std::streamoff(std::size_t(count - take) * LandmarkBytes), std::ios::cur);
        }

        if (!landmarks.empty() && field_sizes.size() < 200) {
            field_sizes.push_back(landmarks[0].field_size);
        }
        data.frame_ids.push_back(frame_id);
        data.has_motion.push_back(landmarks.empty() ? 0 : 1);
        frames.push_back(std::move(landmarks));
    }

    std::size_t frame_count = frames.size();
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
        : std::int16_t(std::clamp(std::lround(median(field_sizes)), 16L, 256L));

    std::vector<double> dx(frame_count, 0.0);
    std::vector<double> dy(frame_count, 0.0);
    std::vector<double> da(frame_count, 0.0);

    for (std::size_t t = 0; t < frame_count; ++t) {
        const auto& landmarks = frames[t];
        if (landmarks.empty()) continue;

        std::vector<double> vx_list, vy_list, residuals;
        vx_list.reserve(landmarks.size());
        vy_list.reserve(landmarks.size());
        residuals.reserve(landmarks.size());

        for (const auto& landmark : landmarks) {
            vx_list.push_back(landmark.vx);
            vy_list.push_back(landmark.vy);
        }
        double median_vx = median(vx_list);
        double median_vy = median(vy_list);
        for (const auto& landmark : landmarks) {
            residuals.push_back(std::hypot(landmark.vx - median_vx, landmark.vy - median_vy));
        }

        double inlier_limit = std::max(3.5, 2.5 * 1.4826 * median(residuals));
        double weight_sum = 0.0;
        double mean_x = 0.0, mean_y = 0.0;
        double mean_vx = 0.0, mean_vy = 0.0;
        std::vector<std::size_t> inliers;

        for (std::size_t i = 0; i < landmarks.size(); ++i) {
            if (residuals[i] <= inlier_limit) {
                inliers.push_back(i);
                double weight = std::max(0.05, landmarks[i].contrast) / (1.0 + std::max(0.0, landmarks[i].match));
                weight_sum += weight;
                mean_x += weight * landmarks[i].fx;
                mean_y += weight * landmarks[i].fy;
                mean_vx += weight * landmarks[i].vx;
                mean_vy += weight * landmarks[i].vy;
            }
        }
        if (inliers.size() < 4 || weight_sum <= 1e-9) {
            dx[t] = median_vx;
            dy[t] = median_vy;
            continue;
        }

        mean_x /= weight_sum;
        mean_y /= weight_sum;
        mean_vx /= weight_sum;
        mean_vy /= weight_sum;

        double numerator = 0.0;
        double denominator = 0.0;
        for (std::size_t i : inliers) {
            double weight = std::max(0.05, landmarks[i].contrast) / (1.0 + std::max(0.0, landmarks[i].match));
            double px = landmarks[i].fx - mean_x;
            double py = landmarks[i].fy - mean_y;
            numerator += weight * (px * (landmarks[i].vy - mean_vy) - py * (landmarks[i].vx - mean_vx));
            denominator += weight * (px * px + py * py);
        }

        double delta_angle = std::clamp(denominator > 100.0 ? numerator / denominator : 0.0, -0.10, 0.10);
        dx[t] = mean_vx + delta_angle * (mean_y - data.center_y);
        dy[t] = mean_vy - delta_angle * (mean_x - data.center_x);
        da[t] = delta_angle;
    }

    for (std::size_t t = 2; t + 2 < frame_count; ++t) {
        double med_x = median({dx[t - 2], dx[t - 1], dx[t], dx[t + 1], dx[t + 2]});
        double med_y = median({dy[t - 2], dy[t - 1], dy[t], dy[t + 1], dy[t + 2]});
        double med_a = median({da[t - 2], da[t - 1], da[t], da[t + 1], da[t + 2]});
        if (std::abs(dx[t] - med_x) > 45.0) dx[t] = med_x;
        if (std::abs(dy[t] - med_y) > 45.0) dy[t] = med_y;
        if (std::abs(da[t] - med_a) > 0.05) da[t] = med_a;
    }

    for (std::size_t t = 1; t < frame_count; ++t) {
        data.x[t] = data.x[t - 1] + dx[t];
        data.y[t] = data.y[t - 1] + dy[t];
        data.angle[t] = data.angle[t - 1] + da[t];
    }

    data.valid = true;
    return data;
}

export Trajectory solve_trajectory(const TrfData& data,
                                   const GimbalSettings& settings,
                                   const std::vector<double>* nudge_x = nullptr,
                                   const std::vector<double>* nudge_y = nullptr,
                                   const std::vector<double>* nudge_angle = nullptr) {
    std::size_t count = data.x.size();
    Trajectory trajectory{
        std::vector<double>(count, 0.0),
        std::vector<double>(count, 0.0),
        std::vector<double>(count, 0.0)
    };
    if (!data.valid || count < 3) return trajectory;

    int radius = std::max(3, settings.radius);
    auto smooth_x = smooth_zero_phase(data.x, radius);
    auto smooth_y = smooth_zero_phase(data.y, radius);
    auto smooth_angle = smooth_zero_phase(data.angle, radius);

    auto soft_clamp = [](double value, double limit) {
        return limit <= 0.0 ? value : limit * std::tanh(value / limit);
    };

    for (std::size_t t = 0; t < count; ++t) {
        double offset_x = (nudge_x && t < nudge_x->size()) ? (*nudge_x)[t] : 0.0;
        double offset_y = (nudge_y && t < nudge_y->size()) ? (*nudge_y)[t] : 0.0;
        double offset_angle = (nudge_angle && t < nudge_angle->size()) ? (*nudge_angle)[t] : 0.0;

        trajectory.shift_x[t] = soft_clamp((data.x[t] - smooth_x[t]) * settings.strength + offset_x, settings.max_shift);
        trajectory.shift_y[t] = soft_clamp((data.y[t] - smooth_y[t]) * settings.strength + offset_y, settings.max_shift);
        trajectory.shift_angle[t] = soft_clamp((data.angle[t] - smooth_angle[t]) * settings.strength + offset_angle, settings.max_angle);
    }

    const double base_x = trajectory.shift_x[0];
    const double base_y = trajectory.shift_y[0];
    const double base_angle = trajectory.shift_angle[0];
    for (std::size_t t = 0; t < std::min<std::size_t>(count, 8); ++t) {
        double weight = 1.0 - double(t) / 8.0;
        trajectory.shift_x[t] -= weight * base_x;
        trajectory.shift_y[t] -= weight * base_y;
        trajectory.shift_angle[t] -= weight * base_angle;
    }
    return trajectory;
}

export Status save_trf(const TrfData& data,
                       const Trajectory& trajectory,
                       const std::filesystem::path& output_path) {
    std::error_code error;
    if (output_path.has_parent_path()) std::filesystem::create_directories(output_path.parent_path(), error);

    auto temp_path = output_path;
    temp_path += ".tmp";
    {
        std::ofstream stream(temp_path, std::ios::binary | std::ios::trunc);
        if (!stream) return fail("Write TRF failed: " + to_utf8(output_path));

        auto raw_header = encode_header(data.header);
        stream.write(raw_header.data(), std::streamsize(raw_header.size()));

        std::array<std::pair<std::int16_t, std::int16_t>, 25> grid{};
        std::size_t grid_index = 0;
        for (int iy = -2; iy <= 2; ++iy) {
            for (int ix = -2; ix <= 2; ++ix) {
                grid[grid_index++] = {
                    std::int16_t(std::lround(data.center_x + ix * 0.5 * data.spread_x)),
                    std::int16_t(std::lround(data.center_y + iy * 0.5 * data.spread_y))
                };
            }
        }

        double quantized_x = 0.0;
        double quantized_y = 0.0;
        double quantized_angle = 0.0;
        std::array<char, 25 * LandmarkBytes> raw_landmarks{};

        for (std::size_t t = 0; t < data.frame_ids.size(); ++t) {
            std::int32_t frame_id = data.frame_ids[t];
            std::int32_t count = data.has_motion[t] ? 25 : 0;
            stream.write(reinterpret_cast<const char*>(&frame_id), 4);
            stream.write(reinterpret_cast<const char*>(&count), 4);
            if (count == 0) continue;

            double delta_x = trajectory.shift_x[t] - quantized_x;
            double delta_y = trajectory.shift_y[t] - quantized_y;
            double delta_angle = trajectory.shift_angle[t] - quantized_angle;

            std::array<TrfLandmark, 25> landmarks{};
            double sum_vx = 0.0;
            double sum_vy = 0.0;

            for (std::size_t i = 0; i < 25; ++i) {
                auto [gx, gy] = grid[i];
                double px = gx - data.center_x;
                double py = gy - data.center_y;
                std::int16_t vx = std::int16_t(std::clamp(std::lround(delta_x - delta_angle * py), -30000L, 30000L));
                std::int16_t vy = std::int16_t(std::clamp(std::lround(delta_y + delta_angle * px), -30000L, 30000L));
                landmarks[i] = TrfLandmark{vx, vy, gx, gy, data.field_size, 0.90, 0.01};
                encode_landmark(landmarks[i], raw_landmarks.data() + i * LandmarkBytes);
                sum_vx += vx;
                sum_vy += vy;
            }

            // Diffuse quantization error from the actual rounded grid vectors into subsequent frames.
            double mean_vx = sum_vx / 25.0;
            double mean_vy = sum_vy / 25.0;
            double numerator = 0.0;
            double denominator = 0.0;
            for (std::size_t i = 0; i < 25; ++i) {
                double px = grid[i].first - data.center_x;
                double py = grid[i].second - data.center_y;
                numerator += px * (landmarks[i].vy - mean_vy) - py * (landmarks[i].vx - mean_vx);
                denominator += px * px + py * py;
            }
            quantized_x += mean_vx;
            quantized_y += mean_vy;
            quantized_angle += (denominator > 100.0 ? numerator / denominator : 0.0);

            stream.write(raw_landmarks.data(), std::streamsize(raw_landmarks.size()));
        }

        stream.flush();
        if (!stream.good()) {
            stream.close();
            std::filesystem::remove(temp_path, error);
            return fail("Flush TRF failed: " + to_utf8(output_path));
        }
    }
    return replace_file(temp_path, output_path);
}

export Status save_nudge(const std::filesystem::path& path,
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
        std::filesystem::remove(path, error);
        return {};
    }

    auto temp_path = path;
    temp_path += ".tmp";
    {
        std::ofstream stream(temp_path, std::ios::binary | std::ios::trunc);
        if (!stream) return fail("Write nudge failed: " + to_utf8(path));
        std::uint32_t count = std::uint32_t(nudge_x.size());
        stream.write("NDG1", 4);
        stream.write(reinterpret_cast<const char*>(&count), 4);
        stream.write(reinterpret_cast<const char*>(nudge_x.data()), std::streamsize(count * sizeof(double)));
        stream.write(reinterpret_cast<const char*>(nudge_y.data()), std::streamsize(count * sizeof(double)));
        stream.write(reinterpret_cast<const char*>(nudge_angle.data()), std::streamsize(count * sizeof(double)));
        stream.flush();
        if (!stream.good()) {
            stream.close();
            std::filesystem::remove(temp_path, error);
            return fail("Flush nudge failed: " + to_utf8(path));
        }
    }
    return replace_file(temp_path, path);
}

export bool load_nudge(const std::filesystem::path& path,
                       std::size_t expected_count,
                       std::vector<double>& nudge_x,
                       std::vector<double>& nudge_y,
                       std::vector<double>& nudge_angle) {
    nudge_x.assign(expected_count, 0.0);
    nudge_y.assign(expected_count, 0.0);
    nudge_angle.assign(expected_count, 0.0);

    std::ifstream stream(path, std::ios::binary);
    char magic[4]{};
    std::uint32_t count = 0;
    if (!stream.read(magic, 4) || std::memcmp(magic, "NDG1", 4) != 0 ||
        !stream.read(reinterpret_cast<char*>(&count), 4) || count != expected_count) {
        return false;
    }

    std::streamsize bytes = std::streamsize(count * sizeof(double));
    if (!stream.read(reinterpret_cast<char*>(nudge_x.data()), bytes) ||
        !stream.read(reinterpret_cast<char*>(nudge_y.data()), bytes) ||
        !stream.read(reinterpret_cast<char*>(nudge_angle.data()), bytes)) {
        nudge_x.assign(expected_count, 0.0);
        nudge_y.assign(expected_count, 0.0);
        nudge_angle.assign(expected_count, 0.0);
        return false;
    }
    return true;
}

export Result<MotionWindow> compute_motion_window(const Workspace& workspace,
                                                  const std::filesystem::path& source,
                                                  double start_time,
                                                  double end_time) {
    auto source_duration = probe_duration(source);
    if (!source_duration) return fail(std::move(source_duration.error()));

    const auto& d = workspace.defaults;
    double win_start = std::max(0.0, std::round((start_time - d.motion_margin) * 100.0) / 100.0);
    double win_end = std::min(*source_duration, std::round((end_time + d.motion_margin) * 100.0) / 100.0);
    double pre_pad = std::min(d.motion_pad, win_start);
    double post_pad = std::min(d.motion_pad, std::max(0.0, *source_duration - win_end));
    double keep_duration = std::max(0.1, win_end - win_start);

    bool default_detect = (d.fps == 30 && d.vidstab_shakiness == 10 &&
                           d.vidstab_accuracy == 15 && d.vidstab_stepsize == 6 &&
                           std::abs(d.motion_pad - 1.0) < 1e-6);
    std::string detect_tag = default_detect
        ? ""
        : std::format("|fps={}|vs={}:{}:{}|pad={}",
                      d.fps, d.vidstab_shakiness, d.vidstab_accuracy, d.vidstab_stepsize,
                      format_number(d.motion_pad, 2));

    return MotionWindow{
        win_start,
        win_end,
        pre_pad,
        keep_duration,
        std::max(0.0, win_start - pre_pad),
        keep_duration + pre_pad + post_pad,
        hash12(std::format("{}|{}|{}{}", workspace.media_key(source), format_number(win_start, 2), format_number(win_end, 2), detect_tag))
    };
}

export Result<std::filesystem::path> ensure_raw_trf(const Workspace& workspace,
                                                    const std::filesystem::path& source,
                                                    const MotionWindow& window) {
    auto output_path = workspace.trf_raw_directory / ("w_" + window.key + ".trf");
    auto fp_path = workspace.trf_raw_directory / ("w_" + window.key + ".fp");
    std::string source_fp = file_fingerprint(source);

    if (is_valid_file(output_path, 500)) {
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

    const auto& d = workspace.defaults;
    auto temp_path = output_path;
    temp_path += ".tmp";
    auto status = run_checked({
        "ffmpeg", "-nostdin", "-y", "-hide_banner", "-loglevel", "warning",
        "-threads", std::to_string(d.threads_detect),
        "-ss", format_number(window.decode_start),
        "-t", format_number(window.decode_duration),
        "-i", to_utf8(source),
        "-vf", std::format("fps={},vidstabdetect=shakiness={}:accuracy={}:stepsize={}:result={}",
                           d.fps, d.vidstab_shakiness, d.vidstab_accuracy, d.vidstab_stepsize,
                           escape_filter(to_utf8(temp_path.filename()))),
        "-f", "null", "-"
    }, workspace.trf_raw_directory, "detect");
    if (!status) return fail(std::move(status.error()));

    auto moved = replace_file(temp_path, output_path);
    if (!moved) return fail(std::move(moved.error()));
    (void)write_text(fp_path, source_fp);
    return output_path;
}

export Result<GimbalSettings> load_gimbal_settings(const std::filesystem::path& path,
                                                   GimbalSettings defaults = {}) {
    std::error_code error;
    if (!std::filesystem::is_regular_file(path, error)) return defaults;

    auto content = read_text(path);
    if (!content) return fail(std::move(content.error()));

    auto values = parse_key_values(*content);
    if (values.contains("radius")) {
        auto parsed = parse_number<int>(values["radius"], "gimbal radius");
        if (!parsed) return fail(std::move(parsed.error()));
        defaults.radius = *parsed;
    }
    if (values.contains("shift")) {
        auto parsed = parse_number<double>(values["shift"], "gimbal shift");
        if (!parsed) return fail(std::move(parsed.error()));
        defaults.max_shift = *parsed;
    }
    if (values.contains("angle")) {
        auto parsed = parse_number<double>(values["angle"], "gimbal angle");
        if (!parsed) return fail(std::move(parsed.error()));
        defaults.max_angle = *parsed;
    }
    if (values.contains("strength")) {
        auto parsed = parse_number<double>(values["strength"], "gimbal strength");
        if (!parsed) return fail(std::move(parsed.error()));
        defaults.strength = *parsed;
    }
    if (values.contains("zoom")) {
        auto parsed = parse_number<double>(values["zoom"], "gimbal zoom");
        if (!parsed) return fail(std::move(parsed.error()));
        defaults.zoom = *parsed;
    }
    return defaults;
}