#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <concepts>
#include <engine/scene/Scene.hpp>
#include <istream>
#include <limits>
#include <map>
#include <ostream>
#include <string>
#include <string_view>
#include <type_traits>
#include <vector>
namespace engine {
namespace {
bool is_space(int c) {
    return c == ' ' || (c >= '\t' && c <= '\r'); // Tab, line feed, \v, \f and \r, whatever the locale.
}
// 10^0 to 10^22: the powers of ten a double holds exactly.
constexpr double exact_powers[] = {1e0,  1e1,  1e2,  1e3,  1e4,  1e5,  1e6,  1e7,  1e8,  1e9,  1e10, 1e11,
                                   1e12, 1e13, 1e14, 1e15, 1e16, 1e17, 1e18, 1e19, 1e20, 1e21, 1e22};
// Digits, perhaps with a minus sign and a point, that make a whole number up to 2^53 over a power of ten: both are
// exact, so one division gives the nearest double, the one std::from_chars gives. False for any other text, which
// from_chars then judges.
bool short_decimal(std::string_view text, double &value) {
    const bool negative = !text.empty() && text.front() == '-';
    if (negative)
        text.remove_prefix(1);
    std::uint64_t digits = 0;
    std::size_t count = 0, after_point = 0;
    bool point = false;
    for (const char c : text) {
        if (c >= '0' && c <= '9') {
            if (++count > 18)
                return false;
            digits = digits * 10 + static_cast<std::uint64_t>(c - '0');
            if (point)
                ++after_point;
        } else if (c == '.' && !point && count)
            point = true;
        else
            return false;
    }
    if (!count || digits > (std::uint64_t(1) << 53))
        return false;
    const double magnitude = static_cast<double>(digits) / exact_powers[after_point];
    value = negative ? -magnitude : magnitude;
    return true;
}
// Reads the stream a window at a time; a token is looked at where it lies in the window.
class Reader {
    std::istream &in_;
    std::array<char, 1 << 16> window_{};
    std::size_t at_ = 0, end_ = 0; // Read and not yet taken: window_[at_, end_).
    std::size_t read_ = 0;         // Bytes read from the stream, at most byte_limit.
    static constexpr std::size_t byte_limit = max_scene_file_bytes;
    static constexpr int none = std::char_traits<char>::eof();
    bool exhausted_ = false;

    // With the window all taken: reads on, keeping its bytes from `keep`, which it moves to the front, and gives the next
    // byte, or `none` at the end. At the limit it reads nothing and gives the byte that would follow, leaving at_ == end_.
    int more(std::size_t &keep) {
        if (read_ == byte_limit)
            return in_.peek();
        const std::size_t kept = end_ - keep;
        std::copy_n(window_.data() + keep, kept, window_.data()); // Forward, so the two may overlap.
        keep = 0;
        at_ = end_ = kept;
        in_.read(window_.data() + end_, static_cast<std::streamsize>(std::min(window_.size() - end_, byte_limit - read_)));
        const auto count = static_cast<std::size_t>(in_.gcount());
        end_ += count;
        read_ += count;
        return count ? std::char_traits<char>::to_int_type(window_[at_]) : none;
    }
    int more() {
        std::size_t nothing = end_;
        return more(nothing);
    }
    // The stream broke, and all it gave before that is taken.
    bool bad() const {
        return at_ == end_ && in_.bad();
    }
    bool take(char &c) {
        if (at_ == end_) {
            if (read_ == byte_limit) {
                exhausted_ = true;
                return false;
            }
            if (more() == none)
                return false;
        }
        c = window_[at_++];
        return true;
    }

  public:
    explicit Reader(std::istream &in) : in_(in) {}
    // True once a read stopped at byte_limit: whatever failed then failed for the size, not for the record.
    bool exhausted() const {
        return exhausted_;
    }
    bool whitespace() {
        for (;;) {
            while (at_ < end_ && is_space(window_[at_]))
                ++at_;
            if (at_ < end_)
                return true;
            const int next = more();
            if (at_ < end_)
                continue;
            if (is_space(next))
                exhausted_ = true;
            return !in_.bad() && !exhausted_;
        }
    }
    // `value` is good until the next read. `limit` is far under the window's size.
    bool token(std::string_view &value, std::size_t limit = 64) {
        if (!whitespace())
            return false;
        std::size_t start = at_;
        for (;;) {
            const std::size_t stop = std::min(end_, start + limit);
            while (at_ < stop && !is_space(window_[at_]))
                ++at_;
            if (at_ < end_) {
                if (!is_space(window_[at_]))
                    return false; // Longer than `limit`.
                break;
            }
            const int next = more(start);
            if (at_ < end_)
                continue;
            if (next == none || is_space(next))
                break;
            exhausted_ = at_ - start < limit;
            return false;
        }
        value = std::string_view(window_.data() + start, at_ - start);
        return !value.empty() && !bad();
    }
    bool token(std::string &value, std::size_t limit) {
        std::string_view text;
        if (!token(text, limit))
            return false;
        value = text;
        return true;
    }
    template <class T> bool number(T &value) {
        std::string_view text;
        if (!token(text))
            return false;
        if constexpr (std::is_same_v<T, double>)
            if (short_decimal(text, value))
                return true;
        const auto result = std::from_chars(text.data(), text.data() + text.size(), value);
        return result.ec == std::errc{} && result.ptr == text.data() + text.size();
    }
    bool name(std::string &value, std::size_t limit = 256) {
        if (!whitespace())
            return false;
        char c = 0;
        if (!take(c) || c != '"')
            return false;
        while (take(c)) {
            if (c == '"')
                return true;
            if (c == '\\' && !take(c))
                return false;
            if (static_cast<unsigned char>(c) < 32 || value.size() >= limit)
                return false;
            value += c;
        }
        return false;
    }
    // "-", or 16 hex digits and a quoted path.
    bool asset_ref(AssetRef &ref) {
        std::string_view text;
        if (!token(text, 16))
            return false;
        if (text == "-")
            return true;
        const auto result = std::from_chars(text.data(), text.data() + text.size(), ref.id, 16);
        return text.size() == 16 && result.ec == std::errc{} && result.ptr == text.data() + text.size() &&
               name(ref.path, max_asset_path_bytes);
    }
    bool end() {
        return whitespace() && at_ == end_ && (read_ < byte_limit || in_.peek() == none);
    }
};
struct Quoted {
    std::string_view text;
};
// The text of a scene as write_scene makes it, kept in memory until it is whole and known to fit in
// max_scene_file_bytes; nothing goes to the caller's stream before that. Its bytes are those an ostream gives in the
// classic locale with max_digits10 digits, as write_scene had them until Milestone 12 (CoreTests compares the two).
class SceneText {
    std::string text_;
    std::array<char, 1 << 16> buffer_{};
    std::size_t used_ = 0;
    bool over_ = false;
    void drain() {
        over_ = over_ || text_.size() + used_ > max_scene_file_bytes;
        if (!over_)
            text_.append(buffer_.data(), used_);
        used_ = 0;
    }
    template <class... Format> SceneText &number(Format... format) {
        constexpr std::size_t longest = 32; // "-2.2250738585072014e-308" has 24.
        if (buffer_.size() - used_ < longest)
            drain();
        const auto result = std::to_chars(buffer_.data() + used_, buffer_.data() + buffer_.size(), format...);
        used_ = static_cast<std::size_t>(result.ptr - buffer_.data());
        return *this;
    }

  public:
    SceneText &operator<<(char c) {
        if (used_ == buffer_.size())
            drain();
        buffer_[used_++] = c;
        return *this;
    }
    SceneText &operator<<(std::string_view text) {
        while (!text.empty()) {
            if (used_ == buffer_.size())
                drain();
            const std::size_t count = std::min(text.size(), buffer_.size() - used_);
            std::copy_n(text.data(), count, buffer_.data() + used_);
            used_ += count;
            text.remove_prefix(count);
        }
        return *this;
    }
    SceneText &operator<<(const char *text) {
        return *this << std::string_view(text);
    }
    // As std::quoted writes it.
    SceneText &operator<<(Quoted quoted) {
        *this << '"';
        for (const char c : quoted.text) {
            if (c == '"' || c == '\\')
                *this << '\\';
            *this << c;
        }
        return *this << '"';
    }
    SceneText &operator<<(bool) = delete; // Flags are written as 0 or 1.
    template <std::integral T> SceneText &operator<<(T value) {
        return number(value);
    }
    SceneText &operator<<(double value) {
        // Most numbers of a scene are whole: under 2^53, 17 digits write them as an integer is written, but for -0.
        if (std::abs(value) < 9007199254740992.0) {
            const auto whole = static_cast<std::int64_t>(value);
            if (static_cast<double>(whole) == value && (whole != 0 || !std::signbit(value)))
                return number(whole);
        }
        return number(value, std::chars_format::general, int(std::numeric_limits<double>::max_digits10));
    }
    // True once the text went past max_scene_file_bytes: what comes after is dropped.
    bool over() const {
        return over_;
    }
    // The last of it; false when the text went past max_scene_file_bytes.
    bool finish() {
        drain();
        return !over_;
    }
    const std::string &text() const {
        return text_;
    }
};
// Where each entity of a scene being read is, by its ID. Of two with one ID the first counts, until Scene::validate
// refuses them.
class EntityIndex {
    std::vector<std::pair<EntityId, std::size_t>> entries_; // By ID.
    std::size_t last_ = 0;

  public:
    static constexpr std::size_t missing = static_cast<std::size_t>(-1);
    explicit EntityIndex(const std::vector<EntityRecord> &entities) {
        entries_.reserve(entities.size());
        for (std::size_t i = 0; i < entities.size(); ++i)
            entries_.emplace_back(entities[i].id, i);
        std::sort(entries_.begin(), entries_.end());
        entries_.erase(std::unique(entries_.begin(), entries_.end(), [](const auto &a, const auto &b) { return a.first == b.first; }),
                       entries_.end());
    }
    // Records mostly come in the order of their entities, so the last one found and the one after it are tried first.
    std::size_t find(EntityId id) {
        for (std::size_t i = last_; i < entries_.size() && i < last_ + 2; ++i)
            if (entries_[i].first == id) {
                last_ = i;
                return entries_[i].second;
            }
        const auto it = std::lower_bound(entries_.begin(), entries_.end(), id, [](const auto &entry, EntityId value) { return entry.first < value; });
        if (it == entries_.end() || it->first != id)
            return missing;
        last_ = static_cast<std::size_t>(it - entries_.begin());
        return it->second;
    }
};
void write_ref(SceneText &out, const AssetRef &ref) {
    if (ref.empty()) {
        out << '-';
        return;
    }
    static constexpr char digits[] = "0123456789abcdef";
    for (int shift = 60; shift >= 0; shift -= 4)
        out << digits[(ref.id >> shift) & 15];
    out << ' ' << Quoted{ref.path};
}
// A script property's value: a type letter, then the value. n 1.5, b 1, t "text", v x y z, c r g b a, e 12, a <ref>.
void write_script_value(SceneText &out, const ScriptValue &value) {
    std::visit(
        [&](const auto &v) {
            using T = std::decay_t<decltype(v)>;
            if constexpr (std::is_same_v<T, double>)
                out << "n " << v;
            else if constexpr (std::is_same_v<T, bool>)
                out << "b " << (v ? 1 : 0);
            else if constexpr (std::is_same_v<T, std::string>)
                out << "t " << Quoted{v};
            else if constexpr (std::is_same_v<T, Vec3>)
                out << "v " << v.x << ' ' << v.y << ' ' << v.z;
            else if constexpr (std::is_same_v<T, ScriptColor>)
                out << "c " << v.r << ' ' << v.g << ' ' << v.b << ' ' << v.a;
            else if constexpr (std::is_same_v<T, EntityLink>)
                out << "e " << v.id;
            else {
                out << "a ";
                write_ref(out, v);
            }
        },
        value);
}
bool read_script_value(Reader &reader, ScriptValue &value) {
    std::string_view tag;
    if (!reader.token(tag, 1))
        return false;
    switch (tag[0]) {
    case 'n': {
        double v = 0;
        if (!reader.number(v))
            return false;
        value = v;
        return true;
    }
    case 'b': {
        int v = -1;
        if (!reader.number(v) || (v != 0 && v != 1))
            return false;
        value = v == 1;
        return true;
    }
    case 't': {
        std::string v;
        if (!reader.name(v, max_script_text_bytes))
            return false;
        value = std::move(v);
        return true;
    }
    case 'v': {
        Vec3 v;
        if (!reader.number(v.x) || !reader.number(v.y) || !reader.number(v.z))
            return false;
        value = v;
        return true;
    }
    case 'c': {
        ScriptColor v;
        if (!reader.number(v.r) || !reader.number(v.g) || !reader.number(v.b) || !reader.number(v.a))
            return false;
        value = v;
        return true;
    }
    case 'e': {
        EntityLink v;
        if (!reader.number(v.id))
            return false;
        value = v;
        return true;
    }
    case 'a': {
        AssetRef v;
        if (!reader.asset_ref(v))
            return false;
        value = std::move(v);
        return true;
    }
    default:
        return false;
    }
}
const char *mesh_token(BuiltinMesh mesh) {
    switch (mesh) {
    case BuiltinMesh::Sphere:
        return "sphere";
    case BuiltinMesh::Plane:
        return "plane";
    default:
        return "cube";
    }
}
const char *body_token(BodyKind kind) {
    return kind == BodyKind::Static ? "static" : kind == BodyKind::Kinematic ? "kinematic" : "dynamic";
}
bool parse_body(std::string_view token, BodyKind &kind) {
    for (auto candidate : {BodyKind::Static, BodyKind::Kinematic, BodyKind::Dynamic})
        if (token == body_token(candidate)) {
            kind = candidate;
            return true;
        }
    return false;
}
const char *shape_token(ColliderShape shape) {
    return shape == ColliderShape::Sphere    ? "sphere"
           : shape == ColliderShape::Capsule ? "capsule"
           : shape == ColliderShape::Mesh    ? "mesh"
           : shape == ColliderShape::Hull    ? "hull"
                                             : "box";
}
// Mesh and hull colliders carry their model's reference after the other fields (Milestone 10).
bool shaped_by_model(ColliderShape shape) { return shape == ColliderShape::Mesh || shape == ColliderShape::Hull; }
bool parse_shape(std::string_view token, ColliderShape &shape) {
    for (auto candidate : {ColliderShape::Sphere, ColliderShape::Box, ColliderShape::Capsule, ColliderShape::Mesh, ColliderShape::Hull})
        if (token == shape_token(candidate)) {
            shape = candidate;
            return true;
        }
    return false;
}
const char *light_token(LightType type) {
    return type == LightType::Point ? "point" : type == LightType::Spot ? "spot" : "directional";
}
const char *collision_token(InstanceCollision collide) {
    return collide == InstanceCollision::Box ? "box" : collide == InstanceCollision::Hull ? "hull" : collide == InstanceCollision::Mesh ? "mesh" : "none";
}
bool parse_collision(std::string_view token, InstanceCollision &collide) {
    for (auto candidate : {InstanceCollision::None, InstanceCollision::Box, InstanceCollision::Hull, InstanceCollision::Mesh})
        if (token == collision_token(candidate)) {
            collide = candidate;
            return true;
        }
    return false;
}
void write_transform(SceneText &out, const Transform &t) {
    out << t.position.x << ' ' << t.position.y << ' ' << t.position.z << ' ' << t.rotation.x << ' ' << t.rotation.y << ' '
        << t.rotation.z << ' ' << t.rotation.w << ' ' << t.scale.x << ' ' << t.scale.y << ' ' << t.scale.z;
}
bool read_transform(Reader &reader, Transform &t) {
    return reader.number(t.position.x) && reader.number(t.position.y) && reader.number(t.position.z) && reader.number(t.rotation.x) &&
           reader.number(t.rotation.y) && reader.number(t.rotation.z) && reader.number(t.rotation.w) && reader.number(t.scale.x) &&
           reader.number(t.scale.y) && reader.number(t.scale.z);
}
const char *source_token(EnvironmentSource source) {
    return source == EnvironmentSource::None ? "none" : source == EnvironmentSource::Image ? "image" : "procedural";
}
bool parse_source(std::string_view token, EnvironmentSource &source) {
    for (auto candidate : {EnvironmentSource::None, EnvironmentSource::Procedural, EnvironmentSource::Image})
        if (token == source_token(candidate)) {
            source = candidate;
            return true;
        }
    return false;
}
const char *tone_token(ToneMapping tone) {
    switch (tone) {
    case ToneMapping::Filmic:
        return "filmic";
    case ToneMapping::Agx:
        return "agx";
    case ToneMapping::PbrNeutral:
        return "pbr_neutral";
    case ToneMapping::Linear:
        return "linear";
    default:
        return "aces";
    }
}
bool parse_tone(std::string_view token, ToneMapping &tone) {
    for (auto candidate : {ToneMapping::Aces, ToneMapping::Filmic, ToneMapping::Agx, ToneMapping::PbrNeutral, ToneMapping::Linear})
        if (token == tone_token(candidate)) {
            tone = candidate;
            return true;
        }
    return false;
}
const char *quality_token(ShadowQuality quality) {
    return quality == ShadowQuality::Off ? "off" : quality == ShadowQuality::Low ? "low" : quality == ShadowQuality::High ? "high" : "medium";
}
bool parse_quality(std::string_view token, ShadowQuality &quality) {
    for (auto candidate : {ShadowQuality::Off, ShadowQuality::Low, ShadowQuality::Medium, ShadowQuality::High})
        if (token == quality_token(candidate)) {
            quality = candidate;
            return true;
        }
    return false;
}
bool parse_mesh(std::string_view token, BuiltinMesh &mesh) {
    for (auto candidate : {BuiltinMesh::Cube, BuiltinMesh::Sphere, BuiltinMesh::Plane})
        if (token == mesh_token(candidate)) {
            mesh = candidate;
            return true;
        }
    return false;
}
} // namespace
Result<void> write_scene(std::ostream &destination, const SceneSnapshot &s) {
    auto valid = Scene::validate(s);
    if (!valid)
        return valid.error();
    try {
        // Written into memory first, so a scene too long to be read again is refused with nothing written.
        SceneText out;
        out << "ENGINE_SCENE " << scene_format_version << ' ' << s.next_id << ' '
            << s.entities.size() << '\n';
        for (const auto &e : s.entities) {
            out << "ENTITY " << e.id << ' ' << e.parent << ' ' << Quoted{e.name} << ' ';
            write_transform(out, e.transform);
            out << '\n';
        }
        // docs/architecture/006-scene-format.md. Sorted by entity, then MESH, CAMERA, LIGHT, BODY,
        // COLLIDER (colliders in list order).
        std::size_t components = 0;
        for (const auto &e : s.entities)
            components += e.components.mesh.has_value() + e.components.camera.has_value() +
                          e.components.light.has_value() + e.components.body.has_value() +
                          e.components.colliders.size() + e.components.environment.has_value() +
                          e.components.behaviors.size() + e.components.emitter.has_value() +
                          e.components.animator.has_value() + (e.components.animator && !e.components.animator->graph.empty()) +
                          e.components.attach.has_value() +
                          (e.components.ragdoll ? 1 + e.components.ragdoll->bones.size() : 0) + e.components.script.has_value() +
                          e.components.instances.has_value() + e.components.interact.has_value() +
                          (e.components.mesh ? e.components.mesh->material_slots.size() : 0);
        out << "COMPONENTS " << components << '\n';
        for (const auto &e : s.entities) {
            if (out.over())
                break;
            if (const auto &m = e.components.mesh)
            {
                out << "MESH " << e.id << ' ' << mesh_token(m->mesh) << ' ' << m->color.x << ' '
                    << m->color.y << ' ' << m->color.z << ' ' << m->roughness << ' ' << m->metallic << ' ';
                write_ref(out, m->mesh_asset);
                out << ' ';
                write_ref(out, m->texture);
                out << ' ';
                write_ref(out, m->material);
                out << ' ' << m->uv_scale_u << ' ' << m->uv_scale_v << '\n';
                for (const auto &slot : m->material_slots) {
                    out << "MATSLOT " << e.id << ' ' << slot.slot << ' ';
                    write_ref(out, slot.material);
                    out << '\n';
                }
            }
            if (const auto &c = e.components.camera)
                out << "CAMERA " << e.id << ' ' << c->vertical_fov_degrees << ' ' << c->near_plane
                    << ' ' << c->far_plane << ' ' << (c->primary ? 1 : 0) << '\n';
            if (const auto &l = e.components.light)
                out << "LIGHT " << e.id << ' '
                    << light_token(l->type) << ' ' << l->color.x
                    << ' ' << l->color.y << ' ' << l->color.z << ' ' << l->intensity << ' '
                    << l->range << ' ' << l->inner_cone_degrees << ' ' << l->outer_cone_degrees << ' '
                    << (l->cast_shadows ? 1 : 0) << '\n';
            if (const auto &b = e.components.body)
                out << "BODY " << e.id << ' ' << body_token(b->kind) << ' ' << b->linear_velocity.x
                    << ' ' << b->linear_velocity.y << ' ' << b->linear_velocity.z << ' '
                    << b->angular_velocity.x << ' ' << b->angular_velocity.y << ' '
                    << b->angular_velocity.z << ' ' << b->linear_damping << ' ' << b->angular_damping
                    << ' ' << b->gravity_scale << ' ' << (b->enable_sleep ? 1 : 0) << ' '
                    << (b->is_bullet ? 1 : 0) << ' ' << (b->lock_rotation ? 1 : 0) << '\n';
            for (const auto &k : e.components.colliders) {
                out << "COLLIDER " << e.id << ' ' << shape_token(k.shape) << ' ' << k.center.x << ' '
                    << k.center.y << ' ' << k.center.z << ' ' << k.rotation.x << ' ' << k.rotation.y
                    << ' ' << k.rotation.z << ' ' << k.rotation.w << ' ' << k.half_extents.x << ' '
                    << k.half_extents.y << ' ' << k.half_extents.z << ' ' << k.radius << ' '
                    << k.half_height << ' ' << k.density << ' ' << k.friction << ' ' << k.restitution
                    << ' ' << (k.sensor ? 1 : 0) << ' ' << (k.events ? 1 : 0) << ' ' << k.category << ' '
                    << k.mask;
                if (shaped_by_model(k.shape)) {
                    out << ' ';
                    write_ref(out, k.model);
                }
                out << '\n';
            }
            if (const auto &v = e.components.environment) {
                out << "ENVIRONMENT " << e.id << ' ' << source_token(v->source) << ' ';
                write_ref(out, v->image);
                out << ' ' << v->sky_color.x << ' ' << v->sky_color.y << ' ' << v->sky_color.z << ' '
                    << v->horizon_color.x << ' ' << v->horizon_color.y << ' ' << v->horizon_color.z << ' '
                    << v->ground_color.x << ' ' << v->ground_color.y << ' ' << v->ground_color.z << ' ' << v->intensity
                    << ' ' << v->rotation_degrees << ' ' << (v->show_skybox ? 1 : 0) << ' ' << v->ev100 << ' '
                    << tone_token(v->tone_mapping) << ' ' << quality_token(v->shadow_quality) << ' ' << v->shadow_distance
                    << ' ' << (v->ambient_occlusion ? 1 : 0) << ' ' << (v->bloom ? 1 : 0) << '\n';
            }
            for (const auto &b : e.components.behaviors) {
                out << "BEHAVIOR " << e.id << ' ' << b.type << ' ' << b.values.size();
                for (const auto &[key, value] : b.values)
                    out << ' ' << key << ' ' << value;
                out << '\n';
            }
            if (const auto &p = e.components.emitter) {
                out << "EMITTER " << e.id << ' ';
                write_ref(out, p->effect);
                out << ' ' << (p->auto_play ? 1 : 0) << ' ' << (p->loop ? 1 : 0) << ' ' << p->rate_scale << '\n';
            }
            if (const auto &a = e.components.animator) {
                out << "ANIMATOR " << e.id << ' ';
                write_ref(out, a->clips);
                out << ' ' << Quoted{a->clip} << ' ' << a->speed << ' ' << (a->loop ? 1 : 0) << ' ' << a->start_time << ' '
                    << (a->preview ? 1 : 0) << '\n';
                // Only with a graph, so a scene without one is written as before (Milestone 11).
                if (!a->graph.empty()) {
                    out << "ANIMGRAPH " << e.id << ' ';
                    write_ref(out, a->graph);
                    out << '\n';
                }
            }
            if (const auto &b = e.components.attach)
                out << "ATTACH " << e.id << ' ' << Quoted{b->bone} << '\n';
            if (const auto &r = e.components.ragdoll) {
                out << "RAGDOLL " << e.id << ' ' << static_cast<int>(r->trigger) << ' ' << r->density << ' ' << r->swing_degrees << ' '
                    << r->twist_degrees << ' ' << r->joint_friction << '\n';
                for (const auto &b : r->bones)
                    out << "RAGBONE " << e.id << ' ' << Quoted{b.bone} << ' ' << static_cast<int>(b.body) << ' ' << b.radius << ' '
                        << b.density << ' ' << b.swing_degrees << ' ' << b.twist_degrees << '\n';
            }
            if (const auto &sc = e.components.script) {
                out << "SCRIPT " << e.id << ' ';
                write_ref(out, sc->script);
                out << ' ' << sc->properties.size();
                for (const auto &p : sc->properties) {
                    out << ' ' << p.name << ' ';
                    write_script_value(out, p.value);
                }
                out << '\n';
            }
            // One record, whatever it places: its I lines are not counted in COMPONENTS (Milestone 12).
            if (const auto &set = e.components.instances) {
                out << "INSTANCES " << e.id << ' ' << collision_token(set->collide) << ' ' << (set->cast_shadows ? 1 : 0) << ' '
                    << set->placements.size() << '\n';
                set->placements.for_each([&](std::size_t, const Transform &placement) {
                    out << "I ";
                    write_transform(out, placement);
                    out << '\n';
                });
            }
            if (const auto &i = e.components.interact) {
                out << "INTERACT " << e.id << ' ';
                write_ref(out, i->object);
                out << ' ' << Quoted{i->key} << ' ' << i->states.size();
                for (const auto &state : i->states)
                    out << ' ' << state.state << ' ' << state.value;
                out << ' ' << i->links.size();
                for (const auto &link : i->links)
                    out << ' ' << link.state << ' ' << Quoted{link.key} << ' ' << link.other;
                out << '\n';
            }
        }
        if (!out.finish())
            return fail(ErrorCode::InvalidArgument,
                        "The scene is too big to save: written out it would be over " +
                            std::to_string(max_scene_file_bytes >> 20) +
                            " MiB, the most a scene file can have and still be opened; nothing was written");
        destination.write(out.text().data(), static_cast<std::streamsize>(out.text().size()));
        if (!destination)
            return fail(ErrorCode::ParseError, "Scene output stream failed");
        return {};
    } catch (const std::ios_base::failure &) {
        return fail(ErrorCode::ParseError, "Scene output stream threw an I/O failure");
    }
}
namespace {
Result<SceneSnapshot> read_records(Reader &reader) {
    try {
        std::string_view word; // Good until the next read.
        unsigned version = 0;
        std::size_t count = 0;
        SceneSnapshot s;
        if (!reader.token(word, 12) || word != "ENGINE_SCENE" || !reader.number(version) ||
            version < 1 || version > scene_format_version || !reader.number(s.next_id) ||
            !reader.number(count))
            return fail(ErrorCode::ParseError,
                        "Invalid scene header or unsupported schema version");
        if (count > Scene::max_entities)
            return fail(ErrorCode::InvalidArgument, "Scene entity limit exceeded");
        s.entities.reserve(count);
        for (std::size_t i = 0; i < count; ++i) {
            EntityRecord e;
            if (!reader.token(word, 6) || word != "ENTITY" || !reader.number(e.id) ||
                !reader.number(e.parent) || !reader.name(e.name) || !read_transform(reader, e.transform))
                return fail(ErrorCode::ParseError,
                            "Malformed entity record or input limit exceeded");
            s.entities.push_back(std::move(e));
        }
        if (version >= 2) {
            std::size_t components = 0;
            if (!reader.token(word, 10) || word != "COMPONENTS" || !reader.number(components))
                return fail(ErrorCode::ParseError, "Missing or malformed COMPONENTS section");
            // Version 2 defined no component kinds; version 3 allows one MESH, CAMERA and LIGHT per entity;
            // version 4 adds one BODY and up to max_colliders_per_entity COLLIDER records; version 6 adds one
            // ENVIRONMENT and up to max_material_slots MATSLOT and max_behaviors_per_entity BEHAVIOR records;
            // version 7 adds one EMITTER, ANIMATOR, ATTACH and RAGDOLL, and up to max_ragdoll_bones RAGBONE records;
            // version 8 adds one SCRIPT, and later one ANIMGRAPH (Milestone 11, the version kept: a file without one is
            // unchanged, and an older reader refuses one with it by the record's name) one INSTANCES (Milestone 12, the
            // same way; its I lines are part of it and not counted) and one INTERACT (Milestone 14, the same way).
            const std::size_t per_entity = version >= 8   ? 13 + max_colliders_per_entity + max_material_slots + max_behaviors_per_entity + max_ragdoll_bones
                                           : version >= 7 ? 9 + max_colliders_per_entity + max_material_slots + max_behaviors_per_entity + max_ragdoll_bones
                                           : version >= 6 ? 5 + max_colliders_per_entity + max_material_slots + max_behaviors_per_entity
                                           : version >= 4 ? 4 + max_colliders_per_entity
                                           : version >= 3 ? 3
                                                          : 0;
            if (components > per_entity * s.entities.size())
                return fail(ErrorCode::ParseError, "Too many component records");
            EntityIndex index(s.entities);
            std::vector<bool> mesh_seen(s.entities.size());
            // Graphs by entity, given to the animators once every record is read: records come in any order.
            std::map<EntityId, AssetRef> graphs;
            std::size_t instances = 0; // Placements announced by the INSTANCES records so far.
            for (std::size_t i = 0; i < components; ++i) {
                EntityId id = 0;
                if (!reader.token(word, 16))
                    return fail(ErrorCode::ParseError, "Malformed component record");
                const std::string kind(word);
                const bool physics = kind == "BODY" || kind == "COLLIDER";
                const bool v6_only = kind == "MATSLOT" || kind == "ENVIRONMENT" || kind == "BEHAVIOR";
                const bool v7_only = kind == "EMITTER" || kind == "ANIMATOR" || kind == "ATTACH" || kind == "RAGDOLL" || kind == "RAGBONE";
                const bool v8_only = kind == "SCRIPT" || kind == "ANIMGRAPH" || kind == "INSTANCES" || kind == "INTERACT";
                if (kind == "I" && version >= 8)
                    return fail(ErrorCode::ParseError, "I line outside an INSTANCES record, or more of them than it counts");
                if ((kind != "MESH" && kind != "CAMERA" && kind != "LIGHT" && !physics && !v6_only && !v7_only && !v8_only) ||
                    (physics && version < 4) || (v6_only && version < 6) || (v7_only && version < 7) || (v8_only && version < 8))
                    return fail(ErrorCode::ParseError, "Unsupported component kind '" + kind + "'");
                const std::size_t entity = reader.number(id) ? index.find(id) : EntityIndex::missing;
                if (entity == EntityIndex::missing)
                    return fail(ErrorCode::ParseError, kind + " record names a missing entity");
                auto &c = s.entities[entity].components;
                bool parsed = false, duplicate = false;
                if (kind == "MESH") {
                    MeshComponent m;
                    duplicate = mesh_seen[entity];
                    mesh_seen[entity] = true;
                    parsed = reader.token(word, 16) && parse_mesh(word, m.mesh) &&
                             reader.number(m.color.x) && reader.number(m.color.y) &&
                             reader.number(m.color.z) && reader.number(m.roughness) &&
                             reader.number(m.metallic) &&
                             (version < 5 || (reader.asset_ref(m.mesh_asset) && reader.asset_ref(m.texture))) &&
                             (version < 6 || (reader.asset_ref(m.material) && reader.number(m.uv_scale_u) && reader.number(m.uv_scale_v)));
                    // Slots may already have been read: records come in any order.
                    if (c.mesh)
                        m.material_slots = std::move(c.mesh->material_slots);
                    c.mesh = std::move(m);
                } else if (kind == "CAMERA") {
                    CameraComponent cam;
                    int primary = -1;
                    duplicate = c.camera.has_value();
                    parsed = reader.number(cam.vertical_fov_degrees) && reader.number(cam.near_plane) &&
                             reader.number(cam.far_plane) && reader.number(primary) &&
                             (primary == 0 || primary == 1);
                    cam.primary = primary == 1;
                    c.camera = cam;
                } else if (kind == "BODY") {
                    RigidBodyComponent b;
                    int sleep = -1, bullet = -1, lock = 0;
                    duplicate = c.body.has_value();
                    parsed = reader.token(word, 16) && parse_body(word, b.kind) &&
                             reader.number(b.linear_velocity.x) && reader.number(b.linear_velocity.y) &&
                             reader.number(b.linear_velocity.z) && reader.number(b.angular_velocity.x) &&
                             reader.number(b.angular_velocity.y) && reader.number(b.angular_velocity.z) &&
                             reader.number(b.linear_damping) && reader.number(b.angular_damping) &&
                             reader.number(b.gravity_scale) && reader.number(sleep) && reader.number(bullet) &&
                             (sleep == 0 || sleep == 1) && (bullet == 0 || bullet == 1) &&
                             (version < 6 || (reader.number(lock) && (lock == 0 || lock == 1)));
                    b.enable_sleep = sleep == 1;
                    b.is_bullet = bullet == 1;
                    b.lock_rotation = lock == 1;
                    c.body = b;
                } else if (kind == "COLLIDER") {
                    ColliderComponent k;
                    int sensor = -1, events = -1;
                    duplicate = c.colliders.size() >= max_colliders_per_entity;
                    parsed = reader.token(word, 16) && parse_shape(word, k.shape) && reader.number(k.center.x) &&
                             reader.number(k.center.y) && reader.number(k.center.z) &&
                             reader.number(k.rotation.x) && reader.number(k.rotation.y) &&
                             reader.number(k.rotation.z) && reader.number(k.rotation.w) &&
                             reader.number(k.half_extents.x) && reader.number(k.half_extents.y) &&
                             reader.number(k.half_extents.z) && reader.number(k.radius) &&
                             reader.number(k.half_height) && reader.number(k.density) &&
                             reader.number(k.friction) && reader.number(k.restitution) &&
                             reader.number(sensor) && reader.number(events) && (sensor == 0 || sensor == 1) &&
                             (events == 0 || events == 1) &&
                             (version < 6 || (reader.number(k.category) && reader.number(k.mask))) &&
                             (!shaped_by_model(k.shape) || reader.asset_ref(k.model));
                    k.sensor = sensor == 1;
                    k.events = events == 1;
                    c.colliders.push_back(std::move(k));
                } else if (kind == "MATSLOT") {
                    MaterialSlot slot;
                    parsed = reader.number(slot.slot) && reader.asset_ref(slot.material);
                    if (!c.mesh)
                        c.mesh = MeshComponent{};
                    // Kept in slot order whatever the record order; Scene::validate rejects a repeated slot.
                    auto &slots = c.mesh->material_slots;
                    duplicate = slots.size() >= max_material_slots;
                    slots.insert(std::upper_bound(slots.begin(), slots.end(), slot.slot,
                                                  [](std::uint32_t value, const MaterialSlot &item) { return value < item.slot; }),
                                 std::move(slot));
                } else if (kind == "ENVIRONMENT") {
                    EnvironmentComponent v;
                    int skybox = -1, occlusion = -1, bloom = -1;
                    duplicate = c.environment.has_value();
                    parsed = reader.token(word, 16) && parse_source(word, v.source) && reader.asset_ref(v.image) &&
                             reader.number(v.sky_color.x) && reader.number(v.sky_color.y) && reader.number(v.sky_color.z) &&
                             reader.number(v.horizon_color.x) && reader.number(v.horizon_color.y) && reader.number(v.horizon_color.z) &&
                             reader.number(v.ground_color.x) && reader.number(v.ground_color.y) && reader.number(v.ground_color.z) &&
                             reader.number(v.intensity) && reader.number(v.rotation_degrees) && reader.number(skybox) &&
                             reader.number(v.ev100) && reader.token(word, 16) && parse_tone(word, v.tone_mapping) &&
                             reader.token(word, 16) && parse_quality(word, v.shadow_quality) &&
                             reader.number(v.shadow_distance) && reader.number(occlusion) && reader.number(bloom) &&
                             (skybox == 0 || skybox == 1) && (occlusion == 0 || occlusion == 1) && (bloom == 0 || bloom == 1);
                    v.show_skybox = skybox == 1;
                    v.ambient_occlusion = occlusion == 1;
                    v.bloom = bloom == 1;
                    c.environment = std::move(v);
                } else if (kind == "BEHAVIOR") {
                    BehaviorComponent b;
                    std::size_t values = 0;
                    duplicate = c.behaviors.size() >= max_behaviors_per_entity;
                    parsed = reader.token(b.type, 32) && reader.number(values);
                    if (parsed && values > max_behavior_values)
                        return fail(ErrorCode::ParseError, "BEHAVIOR record with " + std::to_string(values) + " values: at most " +
                                                               std::to_string(max_behavior_values));
                    for (std::size_t v = 0; parsed && v < values; ++v) {
                        std::pair<std::string, double> entry;
                        parsed = reader.token(entry.first, 32) && reader.number(entry.second);
                        b.values.push_back(std::move(entry));
                    }
                    c.behaviors.push_back(std::move(b));
                } else if (kind == "EMITTER") {
                    ParticleEmitterComponent p;
                    int autoplay = -1, loop = -1;
                    duplicate = c.emitter.has_value();
                    parsed = reader.asset_ref(p.effect) && reader.number(autoplay) && reader.number(loop) &&
                             reader.number(p.rate_scale) && (autoplay == 0 || autoplay == 1) && (loop == 0 || loop == 1);
                    p.auto_play = autoplay == 1;
                    p.loop = loop == 1;
                    c.emitter = std::move(p);
                } else if (kind == "ANIMATOR") {
                    AnimatorComponent a;
                    int loop = -1, preview = -1;
                    duplicate = c.animator.has_value();
                    parsed = reader.asset_ref(a.clips) && reader.name(a.clip, max_clip_name_bytes) && reader.number(a.speed) &&
                             reader.number(loop) && reader.number(a.start_time) && reader.number(preview) && (loop == 0 || loop == 1) &&
                             (preview == 0 || preview == 1);
                    a.loop = loop == 1;
                    a.preview = preview == 1;
                    c.animator = std::move(a);
                } else if (kind == "ANIMGRAPH") {
                    // An animator's graph: written only when there is one, so "-" is refused.
                    AssetRef graph;
                    duplicate = graphs.contains(id);
                    parsed = reader.asset_ref(graph) && !graph.empty();
                    if (!duplicate)
                        graphs.emplace(id, std::move(graph));
                } else if (kind == "ATTACH") {
                    AttachToBoneComponent b;
                    duplicate = c.attach.has_value();
                    parsed = reader.name(b.bone, max_clip_name_bytes);
                    c.attach = std::move(b);
                } else if (kind == "RAGDOLL") {
                    RagdollComponent r;
                    int trigger = -1;
                    duplicate = c.ragdoll.has_value();
                    parsed = reader.number(trigger) && trigger >= 0 && trigger <= 2 && reader.number(r.density) &&
                             reader.number(r.swing_degrees) && reader.number(r.twist_degrees) && reader.number(r.joint_friction);
                    r.trigger = static_cast<RagdollTrigger>(trigger);
                    if (!duplicate)
                        c.ragdoll = std::move(r);
                } else if (kind == "RAGBONE") {
                    // Settings for a bone of the RAGDOLL before it.
                    if (!c.ragdoll)
                        return fail(ErrorCode::ParseError, "RAGBONE record before its entity's RAGDOLL");
                    RagdollBone b;
                    int body = -1;
                    duplicate = c.ragdoll->bones.size() >= max_ragdoll_bones;
                    parsed = reader.name(b.bone, max_clip_name_bytes) && reader.number(body) && body >= 0 && body <= 2 &&
                             reader.number(b.radius) && reader.number(b.density) && reader.number(b.swing_degrees) &&
                             reader.number(b.twist_degrees);
                    b.body = static_cast<RagdollBody>(body);
                    c.ragdoll->bones.push_back(std::move(b));
                } else if (kind == "SCRIPT") {
                    ScriptComponent sc;
                    std::size_t values = 0;
                    duplicate = c.script.has_value();
                    parsed = reader.asset_ref(sc.script) && reader.number(values) && values <= max_script_properties;
                    for (std::size_t v = 0; parsed && v < values; ++v) {
                        ScriptProperty p;
                        parsed = reader.token(p.name, 64) && read_script_value(reader, p.value);
                        sc.properties.push_back(std::move(p));
                    }
                    if (!duplicate)
                        c.script = std::move(sc);
                } else if (kind == "INSTANCES") {
                    // Refused by its first line, before anything is kept of the placements.
                    if (c.instances)
                        return fail(ErrorCode::ParseError, "Duplicate INSTANCES record for one entity");
                    InstancesComponent set;
                    int shadows = -1;
                    std::size_t placements = 0;
                    if (!reader.token(word, 16) || !parse_collision(word, set.collide) || !reader.number(shadows) || (shadows != 0 && shadows != 1) ||
                        !reader.number(placements))
                        return fail(ErrorCode::ParseError, "Malformed INSTANCES record");
                    if (placements > max_instances_per_set)
                        return fail(ErrorCode::ParseError, "INSTANCES record with " + std::to_string(placements) + " instances: at most " +
                                                               std::to_string(max_instances_per_set));
                    if (instances += placements; instances > max_instances_per_scene)
                        return fail(ErrorCode::ParseError, "INSTANCES records with " + std::to_string(instances) + " instances together: at most " +
                                                               std::to_string(max_instances_per_scene) + " in a scene");
                    set.cast_shadows = shadows == 1;
                    // Grows as the lines come: a count that lies about them makes no room.
                    std::vector<Transform> read;
                    for (std::size_t v = 0; v < placements; ++v) {
                        Transform placement;
                        if (!reader.token(word, 1) || word != "I" || !read_transform(reader, placement))
                            return fail(ErrorCode::ParseError, "Malformed I line " + std::to_string(v + 1) + " of " + std::to_string(placements) +
                                                                   " in the INSTANCES record of entity " + std::to_string(id));
                        read.push_back(placement);
                    }
                    set.placements = InstanceList(read);
                    c.instances = std::move(set);
                    parsed = true;
                } else if (kind == "INTERACT") {
                    InteractComponent interact;
                    std::size_t states = 0, links = 0;
                    duplicate = c.interact.has_value();
                    parsed = reader.asset_ref(interact.object) && reader.name(interact.key, max_interact_key_bytes) && reader.number(states) &&
                             states <= max_interact_states;
                    for (std::size_t v = 0; parsed && v < states; ++v) {
                        auto &state = interact.states.emplace_back();
                        parsed = reader.token(state.state, max_interact_key_bytes) && reader.token(state.value, max_interact_key_bytes);
                    }
                    parsed = parsed && reader.number(links) && links <= max_interact_links;
                    for (std::size_t v = 0; parsed && v < links; ++v) {
                        auto &link = interact.links.emplace_back();
                        parsed = reader.token(link.state, max_interact_key_bytes) && reader.name(link.key, max_interact_key_bytes) &&
                                 reader.token(link.other, max_interact_key_bytes);
                    }
                    if (!duplicate)
                        c.interact = std::move(interact);
                } else {
                    LightComponent l;
                    int shadows = 0;
                    std::string type;
                    duplicate = c.light.has_value();
                    parsed = reader.token(type, 16) && (type == "directional" || type == "point" || (version >= 6 && type == "spot")) &&
                             reader.number(l.color.x) && reader.number(l.color.y) &&
                             reader.number(l.color.z) && reader.number(l.intensity) &&
                             reader.number(l.range);
                    l.type = type == "point" ? LightType::Point : type == "spot" ? LightType::Spot : LightType::Directional;
                    if (parsed && version >= 6)
                        parsed = reader.number(l.inner_cone_degrees) && reader.number(l.outer_cone_degrees) &&
                                 reader.number(shadows) && (shadows == 0 || shadows == 1);
                    l.cast_shadows = shadows == 1;
                    c.light = l;
                }
                // Kinds an entity may have many of are refused by count, with the limit; the rest once only.
                if (duplicate) {
                    const std::size_t most = kind == "COLLIDER"  ? max_colliders_per_entity
                                             : kind == "RAGBONE" ? max_ragdoll_bones
                                             : kind == "MATSLOT" ? max_material_slots
                                             : kind == "BEHAVIOR" ? max_behaviors_per_entity
                                                                  : 0;
                    return fail(ErrorCode::ParseError, most ? "Too many " + kind + " records for one entity: at most " + std::to_string(most)
                                                            : "Duplicate " + kind + " record for one entity");
                }
                if (!parsed)
                    return fail(ErrorCode::ParseError, "Malformed " + kind + " record");
            }
            for (auto &[id, graph] : graphs) {
                auto &animator = s.entities[index.find(id)].components.animator;
                if (!animator)
                    return fail(ErrorCode::ParseError, "ANIMGRAPH record on an entity with no ANIMATOR");
                animator->graph = std::move(graph);
            }
        }
        // Before version 3 there were no components and the editor drew every entity as the built-in cube.
        if (version < 3)
            for (auto &e : s.entities)
                e.components.mesh = MeshComponent{};
        if (!reader.end())
            return fail(ErrorCode::ParseError, "Trailing scene content or input limit exceeded");
        auto valid = Scene::validate(s);
        if (!valid)
            return valid.error();
        return s;
    } catch (const std::ios_base::failure &) {
        return fail(ErrorCode::ParseError, "Scene input stream threw an I/O failure");
    }
}
} // namespace
Result<SceneSnapshot> read_scene(std::istream &in) {
    Reader reader(in);
    auto read = read_records(reader);
    // The limit reached inside a record would otherwise be blamed on that record.
    if (!read && reader.exhausted())
        return fail(ErrorCode::ParseError, "The scene file is over " + std::to_string(max_scene_file_bytes >> 20) +
                                               " MiB, the most a scene file can have; it was not read");
    return read;
}

} // namespace engine
