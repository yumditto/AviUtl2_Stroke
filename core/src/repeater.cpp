#include "stroke/repeater.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>

#include "stroke/noise.hpp"
#include "stroke/share_work.hpp"

namespace stroke {

namespace {

constexpr double kFar = 1e6;      // 動かす量の上限 (px・度)
constexpr double kLargest = 100;  // 拡大と太さの上限 (倍)。超えたコピーは描かない

double finite(double v, double fallback) { return std::isfinite(v) ? v : fallback; }

// 1 本ごとの幅が growth 倍になっていくときの、k 本目までの合計 (1 本目の幅が 1)
double grown(double k, double growth) {
    const double n = std::abs(k);
    const double sum = std::abs(growth - 1.0) < 1e-6 ? n : (std::pow(growth, n) - 1.0) / (growth - 1.0);
    return std::copysign(std::min(finite(sum, kFar), kFar), k);
}

double power(double base, double k, double most) { return std::clamp(finite(std::pow(base, std::abs(k)), most), 0.0, most); }

}  // namespace

Move3 copy_move(const CopyPlace& p) {
    constexpr double kTurn = 180.0 / std::numbers::pi;
    return Move3::make({p.x, p.y, p.z}, p.angle_x * kTurn, p.angle_y * kTurn, p.angle * kTurn, p.scale);
}

std::vector<CopyPlace> place_copies(const Repeater& r) {
    const int count = std::clamp(r.count, 1, kMaxRepeat);
    const double random = std::clamp(finite(r.random, 0.0), 0.0, 1.0), growth = std::max(finite(r.growth, 1.0), 0.0);
    const double low = r.mirror ? -(count - 1) * 0.5 : 0.0, high = low + (count - 1);
    std::vector<std::pair<double, int>> order;  // 元の線から遠い順
    for (int i = 0; i < count; ++i) order.push_back({low + i, i});
    std::stable_sort(order.begin(), order.end(), [](const auto& a, const auto& b) { return std::abs(a.first) > std::abs(b.first); });
    std::vector<CopyPlace> out;
    for (const auto& [k, index] : order) {
        // 値ごとに別の乱数を使う。元の線は動かさない
        const auto step = [&, at = k, i = static_cast<std::uint32_t>(index)](std::uint32_t kind) {
            return at == 0.0 || random == 0.0 ? at : at + (low + (high - low) * noise(r.seed, i, kind) - at) * random;
        };
        const auto move = [&](double amount, std::uint32_t kind) { return std::clamp(finite(amount, 0.0) * grown(step(kind), growth), -kFar, kFar); };
        CopyPlace c;
        c.x = move(r.x, 0);
        c.y = move(r.y, 1);
        c.angle = move(r.rotation, 2) * std::numbers::pi / 180.0;
        c.z = move(r.z, 10);
        c.angle_x = move(r.rotation_x, 11) * std::numbers::pi / 180.0;
        c.angle_y = move(r.rotation_y, 12) * std::numbers::pi / 180.0;
        c.scale = power(std::max(finite(r.scale, 1.0), 0.0), step(3), 1e9);
        c.width = power(std::max(finite(r.width, 1.0), 0.0), step(4), 1e9);
        if (c.scale > kLargest || c.width > kLargest) continue;  // 画面をはるかに超えていて、重いだけ
        c.opacity = power(std::clamp(finite(r.opacity, 1.0), 0.0, 1.0), step(5), 1.0);
        c.hue = std::remainder(finite(r.hue, 0.0) * step(6), 360.0);
        c.parallel = move(r.parallel, 7);
        c.trim = finite(r.trim, 0.0) * std::abs(step(8));
        c.time = finite(r.time, 0.0) * std::abs(step(9));
        c.deform = power(std::max(finite(r.deform, 1.0), 0.0), step(13), kLargest);
        c.wave = finite(r.wave, 0.0) * step(14);  // 両側へ並べたときも、端から端まで続けて流れるように、向きを残す
        out.push_back(c);
    }
    if (out.empty()) out.emplace_back();
    return out;
}

Hull::Hull(const std::vector<FlatContour>& lines) {
    std::vector<Vec3> all;
    std::size_t count = 0;
    for (const FlatContour& c : lines) count += c.points.size();
    all.reserve(count);
    for (const FlatContour& c : lines) {
        for (const FlatPoint& p : c.points) all.push_back({p.p.x, p.p.y, 0.0});
    }
    std::sort(all.begin(), all.end(), [](const Vec3& a, const Vec3& b) { return a.x < b.x || (a.x == b.x && a.y < b.y); });
    // 凸包 (Andrew の方法)。下側と上側を順に作る
    const auto turn = [](const Vec3& a, const Vec3& b, const Vec3& c) { return (b.x - a.x) * (c.y - a.y) - (b.y - a.y) * (c.x - a.x); };
    for (int side = 0; side < 2; ++side) {
        const std::size_t base = points_.size();
        for (const Vec3& p : all) {
            while (points_.size() >= base + 2 && turn(points_[points_.size() - 2], points_.back(), p) <= 0.0) points_.pop_back();
            points_.push_back(p);
        }
        std::reverse(all.begin(), all.end());
    }
}

void Hull::add_to(Bounds& area, bool& any, double reach, const CopyPlace& place) const {
    if (points_.empty()) return;
    const double c = std::cos(place.angle) * place.scale, s = std::sin(place.angle) * place.scale;
    double left = 1e30, top = 1e30, right = -1e30, bottom = -1e30;
    for (const Vec3& p : points_) {
        const double x = p.x * c - p.y * s, y = p.x * s + p.y * c;
        left = std::min(left, x);
        right = std::max(right, x);
        top = std::min(top, y);
        bottom = std::max(bottom, y);
    }
    const double r = std::max(reach * place.scale, 0.5);
    const Bounds b{static_cast<float>(left - r + place.x), static_cast<float>(top - r + place.y), static_cast<float>(right + r + place.x),
                   static_cast<float>(bottom + r + place.y)};
    area = any ? Bounds{std::min(area.left, b.left), std::min(area.top, b.top), std::max(area.right, b.right), std::max(area.bottom, b.bottom)} : b;
    any = true;
}

void merge_meshes(StrokeMesh& all, std::span<const StrokeMesh> meshes, std::size_t workers, bool last_first) {
    struct Start {
        std::size_t node = 0, piece = 0;
    };
    std::vector<Start> starts;
    starts.reserve(meshes.size() + 1);
    starts.emplace_back();
    bool any = false;
    all.bounds = {};
    for (const StrokeMesh& m : meshes) {
        starts.push_back({starts.back().node + m.nodes.size(), starts.back().piece + m.pieces.size()});
        if (m.pieces.empty()) continue;
        const Bounds &a = all.bounds, &b = m.bounds;
        all.bounds = any ? Bounds{std::min(a.left, b.left), std::min(a.top, b.top), std::max(a.right, b.right), std::max(a.bottom, b.bottom)} : b;
        any = true;
    }
    all.nodes.resize(starts.back().node);
    all.pieces.resize(starts.back().piece);
    share_work(meshes.size(), workers, [&](std::size_t i) {
        const auto base = static_cast<std::uint32_t>(starts[i].node);
        expand::Node* node = all.nodes.data() + starts[i].node;
        for (const expand::Node& n : meshes[i].nodes) {
            *node = n;
            node++->copy = static_cast<float>(i);
        }
        expand::Piece* piece = all.pieces.data() + (last_first ? all.pieces.size() - starts[i + 1].piece : starts[i].piece);
        for (expand::Piece p : meshes[i].pieces) {
            p.node += base;
            p.next += base;
            if (p.clip_start) p.clip_start += base;
            if (p.clip_end) p.clip_end += base;
            *piece++ = p;
        }
    });
}

}  // namespace stroke
