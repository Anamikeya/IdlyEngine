#include "drawn_solid.h"
#include "matrix_tools.h"
#include <algorithm>
#include <cmath>
#include <numbers>
#include <optional>

namespace engine::runtime {
namespace {
using D = glm::dvec3;
D vec(const DrawnSolid::Point &p) { return {p[0], p[1], p[2]}; }

// The nearest point of a triangle.
D nearest(const D &p, const D &a, const D &b, const D &c) {
    const D ab = b - a, ac = c - a, ap = p - a;
    const double d1 = glm::dot(ab, ap), d2 = glm::dot(ac, ap);
    if (d1 <= 0 && d2 <= 0) return a;
    const D bp = p - b;
    const double d3 = glm::dot(ab, bp), d4 = glm::dot(ac, bp);
    if (d3 >= 0 && d4 <= d3) return b;
    if (const double vc = d1 * d4 - d3 * d2; vc <= 0 && d1 >= 0 && d3 <= 0) return a + ab * (d1 / (d1 - d3));
    const D cp = p - c;
    const double d5 = glm::dot(ab, cp), d6 = glm::dot(ac, cp);
    if (d6 >= 0 && d5 <= d6) return c;
    if (const double vb = d5 * d2 - d1 * d6; vb <= 0 && d2 >= 0 && d6 <= 0) return a + ac * (d2 / (d2 - d6));
    const double va = d3 * d6 - d5 * d4;
    if (va <= 0 && d4 - d3 >= 0 && d5 - d6 >= 0) return b + (c - b) * ((d4 - d3) / ((d4 - d3) + (d5 - d6)));
    const double vb = d5 * d2 - d1 * d6, vc = d1 * d4 - d3 * d2, sum = va + vb + vc;
    return a + ab * (vb / sum) + ac * (vc / sum);
}

// Between two pieces of line.
double apart(const D &p1, const D &q1, const D &p2, const D &q2) {
    const D d1 = q1 - p1, d2 = q2 - p2, r = p1 - p2;
    const double a = glm::dot(d1, d1), e = glm::dot(d2, d2), f = glm::dot(d2, r);
    double s = 0, t = 0;
    if (a <= 1e-12 && e <= 1e-12) return glm::length(r);
    if (a <= 1e-12) t = std::clamp(f / e, 0.0, 1.0);
    else {
        const double c = glm::dot(d1, r);
        if (e <= 1e-12) s = std::clamp(-c / a, 0.0, 1.0);
        else {
            const double b = glm::dot(d1, d2), denominator = a * e - b * b;
            if (denominator > 1e-12) s = std::clamp((b * f - c * e) / denominator, 0.0, 1.0);
            t = (b * s + f) / e;
            if (t < 0) t = 0, s = std::clamp(-c / a, 0.0, 1.0);
            else if (t > 1) t = 1, s = std::clamp((b - c) / a, 0.0, 1.0);
        }
    }
    return glm::length(p1 + d1 * s - p2 - d2 * t);
}

// Where the line from `from` along `way` crosses a triangle, in lengths of `way`, and through its front (1) or its back (-1).
std::optional<std::pair<double, int>> crossing(const D &from, const D &way, const D &a, const D &b, const D &c) {
    const D e1 = b - a, e2 = c - a, h = glm::cross(way, e2);
    const double det = glm::dot(e1, h);
    if (std::abs(det) < 1e-14) return std::nullopt;
    const D s = from - a;
    const double u = glm::dot(s, h) / det;
    if (u < 0 || u > 1) return std::nullopt;
    const D q = glm::cross(s, e1);
    const double v = glm::dot(way, q) / det;
    if (v < 0 || u + v > 1) return std::nullopt;
    return std::pair{glm::dot(e2, q) / det, det > 0 ? 1 : -1};
}
} // namespace

bool DrawnSolid::has_collider(const Scene &scene, EntityId id) { return !scene.view(id)->colliders().empty(); }

void DrawnSolid::add(const Scene &scene, const GameContent &content, EntityId id) {
    const auto view = scene.view(id);
    const auto *mesh = view->get<MeshComponent>();
    const auto world = scene.world_transform(id);
    if (!mesh || !world || view->get<InstancesComponent>()) return;
    const glm::dmat4 m = glm::make_mat4(world->matrix.data());
    const bool turned_out = glm::determinant(glm::dmat3(m)) >= 0;
    const D middle = vec(middle_);
    Piece piece;
    const auto face = [&](const D &x, const D &y, const D &z) {
        const D a(m * glm::dvec4(x, 1)), b(m * glm::dvec4(turned_out ? y : z, 1)), c(m * glm::dvec4(turned_out ? z : y, 1));
        if (glm::any(glm::greaterThan(glm::min(a, glm::min(b, c)), middle + radius_)) || glm::any(glm::lessThan(glm::max(a, glm::max(b, c)), middle - radius_))) return;
        piece.faces.push_back({Point{a.x, a.y, a.z}, Point{b.x, b.y, b.z}, Point{c.x, c.y, c.z}});
    };
    if (!mesh->mesh_asset.empty()) {
        const auto model = content.model(mesh->mesh_asset);
        if (!model || !model->skin.joints.empty()) return;
        const auto at = [&](std::uint32_t i) {
            const auto &p = model->vertices[i].position;
            return D(p[0], p[1], p[2]);
        };
        for (std::size_t i = 0; i + 2 < model->indices.size(); i += 3) face(at(model->indices[i]), at(model->indices[i + 1]), at(model->indices[i + 2]));
    } else if (mesh->mesh == BuiltinMesh::Cube) {
        for (int axis = 0; axis < 3; ++axis)
            for (const double side : {-0.5, 0.5}) {
                D out(0), u(0), v(0);
                out[axis] = side;
                u[(axis + 1) % 3] = side; // So that u x v points outwards.
                v[(axis + 2) % 3] = 0.5;
                face(out - u - v, out + u - v, out + u + v);
                face(out - u - v, out + u + v, out - u + v);
            }
    } else if (mesh->mesh == BuiltinMesh::Sphere) {
        constexpr int round = 24, up = 12;
        const auto at = [](int i, int j) {
            const double along = i * 2 * std::numbers::pi / round, down = j * std::numbers::pi / up;
            return D(std::sin(down) * std::cos(along), std::cos(down), -std::sin(down) * std::sin(along)) * 0.5;
        };
        for (int j = 0; j < up; ++j)
            for (int i = 0; i < round; ++i) {
                if (j + 1 < up) face(at(i, j), at(i, j + 1), at(i + 1, j + 1));
                if (j > 0) face(at(i, j), at(i + 1, j + 1), at(i + 1, j));
            }
    } else { // A plane, which looks up.
        face({-0.5, 0, -0.5}, {-0.5, 0, 0.5}, {0.5, 0, 0.5});
        face({-0.5, 0, -0.5}, {0.5, 0, 0.5}, {0.5, 0, -0.5});
    }
    known_ = true;
    if (!piece.faces.empty()) pieces_.push_back(std::move(piece));
}

double DrawnSolid::depth(const Point &from, const Point &to, double radius) const {
    const D a = vec(from), b = vec(to), low = glm::min(a, b) - radius, high = glm::max(a, b) + radius;
    double least = radius;
    for (const auto &piece : pieces_) {
        // Inside a closed piece every way out goes through one more back than front; a piece open somewhere has a way without.
        const D middle = (a + b) * 0.5;
        static const std::array<D, 3> ways{D(0.31, 0.92, 0.24), D(-0.57, -0.61, 0.55), D(0.73, -0.12, -0.67)};
        std::array<int, 3> out{};
        for (const auto &f : piece.faces) {
            const D x = vec(f[0]), y = vec(f[1]), z = vec(f[2]);
            for (std::size_t w = 0; w < ways.size(); ++w)
                if (const auto hit = crossing(middle, ways[w], x, y, z); hit && hit->first > 0) out[w] -= hit->second;
            if (glm::any(glm::greaterThan(glm::min(x, glm::min(y, z)), high)) || glm::any(glm::lessThan(glm::max(x, glm::max(y, z)), low))) continue;
            if (const auto hit = crossing(a, b - a, x, y, z); hit && hit->first >= 0 && hit->first <= 1) return radius;
            least = std::min({least, glm::length(nearest(a, x, y, z) - a), glm::length(nearest(b, x, y, z) - b), apart(a, b, x, y), apart(a, b, y, z), apart(a, b, z, x)});
        }
        if (std::ranges::all_of(out, [](int n) { return n > 0; })) return radius;
    }
    return radius - least;
}

double DrawnSolid::below(const Point &from, double most) const {
    double first = most;
    for (const auto &piece : pieces_)
        for (const auto &f : piece.faces)
            if (const auto hit = crossing(vec(from), D(0, -1, 0), vec(f[0]), vec(f[1]), vec(f[2])); hit && hit->first >= 0) first = std::min(first, hit->first);
    return first;
}

} // namespace engine::runtime
