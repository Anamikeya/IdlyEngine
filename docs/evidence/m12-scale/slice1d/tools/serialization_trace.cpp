// Milestone 12, slice 1d: what the scene reader and writer give for many scenes and texts, one line a case, so the texts of
// two builds can be compared (compare_serialization.py builds and runs both).
//   trace.exe <scene>...
#include <engine/scene/Scene.hpp>
#include <bit>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <iostream>
#include <iterator>
#include <limits>
#include <random>
#include <sstream>
#include <utility>
using namespace engine;
namespace {
std::mt19937_64 rng(2026);
std::uint64_t below(std::uint64_t n) { return rng() % n; }
bool one_in(std::uint64_t n) { return below(n) == 0; }
std::uint64_t hash(std::string_view text) {
    std::uint64_t h = 14695981039346656037ull;
    for (const char c : text) h = (h ^ static_cast<unsigned char>(c)) * 1099511628211ull;
    return h;
}
void show_read(const char *what, const Result<SceneSnapshot> &read) {
    if (!read) { std::printf("%s refused %d %s\n", what, int(read.error().code), read.error().message.c_str()); return; }
    std::ostringstream out;
    const auto written = write_scene(out, read.value());
    std::printf("%s ok %zu entities %016llx %zu bytes%s\n", what, read.value().entities.size(), static_cast<unsigned long long>(hash(out.view())), out.view().size(), written ? "" : " NOT WRITTEN");
}
void read_text(const char *what, const std::string &text) {
    std::istringstream in(text);
    show_read(what, read_scene(in));
}
double any_finite() {
    for (;;) {
        double v = 0;
        switch (below(6)) {
        case 0: v = std::bit_cast<double>(rng()); break;
        case 1: v = double(below(2000)) - 1000; break;
        case 2: v = double(below(2000000)) / 1000 - 1000; break;
        case 3: v = double(rng() >> below(64)); break;
        case 4: v = std::ldexp(double(rng() >> 11), -int(below(1074))); break;
        default: v = std::bit_cast<double>(std::uint64_t(below(1u << 20))) * (one_in(2) ? -1 : 1); break;
        }
        if (std::isfinite(v)) return v;
    }
}
double unit() { return one_in(3) ? double(below(2)) : double(below(1000001)) / 1000000; }
double positive() { const double v = std::abs(any_finite()); return v > 0 ? v : 1; }
Vec3 color() { return {unit(), unit(), unit()}; }
Vec3 vector() { return {any_finite(), any_finite(), any_finite()}; }
double place() { return one_in(2) ? double(below(200)) - 100 : (double(rng() >> 11) / 9007199254740992.0 - 0.5) * 1e4; }
Quaternion turn() {
    if (one_in(3)) return {};
    Quaternion q{unit() - 0.5, unit() - 0.5, unit() - 0.5, unit() + 0.1};
    const double l = std::sqrt(q.x * q.x + q.y * q.y + q.z * q.z + q.w * q.w);
    return {q.x / l, q.y / l, q.z / l, q.w / l};
}
std::string text(std::size_t most) {
    static const char *parts[] = {"a", "Piece", "\"", "\\", " ", "\xc3\xa9", "42", ".", "/", "'", "\x7f"};
    std::string s;
    for (std::uint64_t n = 1 + below(6); n; --n) s += parts[below(std::size(parts) - 1)];
    if (one_in(40)) s.append(most, 'x');
    if (s.size() > most) s.resize(most);
    return s;
}
AssetRef ref() { return one_in(3) ? AssetRef{} : AssetRef{rng() | 1, "f/" + text(1000)}; }
AssetRef sure_ref() { return {rng() | 1, "f/" + text(1000)}; }
EntityRecord entity(EntityId id) {
    EntityRecord e{id, text(256), id > 1 && one_in(2) ? 1 + below(id - 1) : 0, {{place(), place(), place()}, turn(), {}}, {}};
    e.transform.scale = one_in(2) ? Vec3{1, 1, 1} : Vec3{unit() + 0.5, -unit() - 0.5, unit() + 0.01};
    auto &c = e.components;
    if (one_in(2)) {
        MeshComponent m;
        m.mesh = BuiltinMesh(1 + below(3)); m.color = color(); m.roughness = unit(); m.metallic = unit();
        m.mesh_asset = ref(); m.texture = ref(); m.material = ref(); m.uv_scale_u = positive(); m.uv_scale_v = positive();
        for (std::uint32_t slot = 0; one_in(2) && m.material_slots.size() < 9; slot += 1 + std::uint32_t(below(3))) m.material_slots.push_back({slot, sure_ref()});
        c.mesh = m;
    }
    if (one_in(6)) { CameraComponent v; v.vertical_fov_degrees = 1 + unit() * 178; v.near_plane = 0.01 + unit(); v.far_plane = 2 + unit() * 1e6; v.primary = one_in(2); c.camera = v; }
    if (one_in(6)) {
        LightComponent l;
        l.type = one_in(3) ? LightType::Directional : one_in(2) ? LightType::Point : LightType::Spot;
        l.color = color(); l.intensity = std::abs(any_finite()); l.range = positive(); l.inner_cone_degrees = unit() * 40; l.outer_cone_degrees = 40 + unit() * 50; l.cast_shadows = one_in(2);
        c.light = l;
    }
    if (one_in(2)) {
        RigidBodyComponent b;
        b.kind = one_in(2) ? BodyKind::Static : one_in(2) ? BodyKind::Kinematic : BodyKind::Dynamic;
        b.linear_velocity = vector(); b.angular_velocity = vector(); b.linear_damping = std::abs(any_finite()); b.angular_damping = unit(); b.gravity_scale = any_finite();
        b.enable_sleep = one_in(2); b.is_bullet = one_in(2); b.lock_rotation = one_in(2);
        c.body = b;
    }
    while (one_in(2) && c.colliders.size() < 6) {
        ColliderComponent k;
        const ColliderShape shapes[] = {ColliderShape::Sphere, ColliderShape::Box, ColliderShape::Capsule, ColliderShape::Mesh, ColliderShape::Hull};
        k.shape = shapes[below(5)]; k.center = vector(); k.rotation = turn(); k.half_extents = {positive(), positive(), positive()}; k.radius = positive(); k.half_height = std::abs(any_finite());
        k.density = std::abs(any_finite()); k.friction = unit(); k.restitution = unit(); k.sensor = one_in(2); k.events = one_in(2); k.category = rng(); k.mask = rng() >> below(64);
        k.model = ref();
        c.colliders.push_back(k);
    }
    if (one_in(8)) {
        EnvironmentComponent v;
        v.source = one_in(2) ? EnvironmentSource::Procedural : EnvironmentSource::None; v.image = ref(); v.sky_color = color(); v.horizon_color = color(); v.ground_color = color();
        v.intensity = std::abs(any_finite()); v.rotation_degrees = any_finite(); v.show_skybox = one_in(2); v.ev100 = unit() * 50 - 20;
        const ToneMapping tones[] = {ToneMapping::Aces, ToneMapping::Filmic, ToneMapping::Agx, ToneMapping::PbrNeutral, ToneMapping::Linear};
        v.tone_mapping = tones[below(5)]; v.shadow_quality = ShadowQuality(below(4)); v.shadow_distance = positive(); v.ambient_occlusion = one_in(2); v.bloom = one_in(2);
        c.environment = v;
    }
    while (one_in(3) && c.behaviors.size() < 16) {
        BehaviorComponent b{"b" + std::to_string(c.behaviors.size()), {}};
        for (std::uint64_t n = below(33); n; --n) b.values.emplace_back("k" + std::to_string(n), any_finite());
        c.behaviors.push_back(std::move(b));
    }
    if (one_in(8)) { ParticleEmitterComponent p; p.effect = ref(); p.auto_play = one_in(2); p.loop = one_in(2); p.rate_scale = unit() * 1000; c.emitter = p; }
    if (one_in(8)) { AnimatorComponent a; a.clips = ref(); a.clip = one_in(4) ? "" : "Walk \"x\""; a.speed = unit() * 20 - 10; a.loop = one_in(2); a.start_time = unit(); a.preview = one_in(2); a.graph = ref(); c.animator = a; }
    if (one_in(8)) c.attach = AttachToBoneComponent{"hand \\ \"r\""};
    if (one_in(8)) {
        RagdollComponent r;
        r.trigger = RagdollTrigger(below(3)); r.density = 1 + unit() * 1000; r.swing_degrees = unit() * 180; r.twist_degrees = unit() * 178; r.joint_friction = unit();
        for (std::uint64_t n = below(5); n; --n) { RagdollBone b; b.bone = "bone " + std::to_string(n); b.body = RagdollBody(below(3)); b.radius = unit(); b.density = unit(); b.swing_degrees = one_in(2) ? -1 : unit(); b.twist_degrees = one_in(2) ? -1 : unit(); r.bones.push_back(b); }
        c.ragdoll = r;
    }
    if (one_in(4)) {
        ScriptComponent s;
        s.script = ref();
        for (std::uint64_t n = below(9); n; --n) {
            ScriptValue v;
            switch (below(7)) {
            case 0: v = any_finite(); break;
            case 1: v = one_in(2); break;
            case 2: v = text(4096); break;
            case 3: v = vector(); break;
            case 4: v = ScriptColor{unit(), unit(), unit(), unit()}; break;
            case 5: v = EntityLink{rng()}; break;
            default: v = ref(); break;
            }
            s.properties.push_back({"p_" + std::to_string(n), std::move(v)});
        }
        c.script = s;
    }
    return e;
}
// Text, spaces up to a size, then what trails: files around the 256 MiB a scene may have.
struct Padded : std::streambuf {
    std::string first, last;
    std::string spaces = std::string(1 << 16, ' ');
    std::size_t left;
    int part = 0;
    Padded(std::string text, std::size_t bytes, std::string end) : first(std::move(text)), last(std::move(end)), left(bytes - first.size() - last.size()) {}
    int_type give(std::string &s, std::size_t n) { setg(s.data(), s.data(), s.data() + n); return traits_type::to_int_type(s[0]); }
    int_type underflow() override {
        if (part == 0) { part = 1; return give(first, first.size()); }
        if (left) { const auto n = std::min(left, spaces.size()); left -= n; return give(spaces, n); }
        if (part == 1 && !last.empty()) { part = 2; return give(last, last.size()); }
        return traits_type::eof();
    }
};
} // namespace
int main(int argc, char **argv) {
    std::vector<std::string> texts;
    // Every scene of the repository: read, and written again.
    for (int i = 1; i < argc; ++i) {
        std::ifstream in(argv[i], std::ios::binary);
        texts.emplace_back(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
        read_text("repository", texts.back());
    }
    // Scenes at random with every component: written, read back, compared.
    for (int i = 0; i < 4000; ++i) {
        SceneSnapshot s;
        for (EntityId id = 1, count = below(25); id <= count; ++id) s.entities.push_back(entity(id));
        s.next_id = s.entities.size() + 1 + below(3);
        std::ostringstream out;
        const auto written = write_scene(out, s);
        if (!written) { std::printf("random refused %s\n", written.error().message.c_str()); continue; }
        std::printf("random ok %016llx %zu bytes\n", static_cast<unsigned long long>(hash(out.view())), out.view().size());
        std::istringstream in(out.str());
        const auto back = read_scene(in);
        std::printf("random read %s\n", !back ? back.error().message.c_str() : back.value() == s ? "the same" : "with a collider's unused model dropped");
        if (i < 400) texts.push_back(out.str());
    }
    // Those texts damaged: a token gone, doubled, or another in its place, two swapped, a byte changed, cut short.
    static const char *odd[] = {"-", "0", "1", "-1", "2", "+1", "1.", ".5", "1e5", "1e400", "1e-400", "nan", "inf", "x", "\"", "\"\"", "\"a", "\"a\\", "MESH", "BODY", "ENTITY", "COLLIDER", "RAGBONE",
                                "ANIMGRAPH", "SCRIPT", "INSTANCES", "0123456789abcdef", "0123456789ABCDEF", "0123456789abcde", "18446744073709551616", "99999999999999999999", "0x1", "1,5", "box", "spot"};
    for (int i = 0; i < 150000; ++i) {
        std::string t = texts[below(texts.size())];
        if (t.size() > 60000) t = texts.back();
        for (std::uint64_t n = 1 + below(2); n; --n) {
            const auto token_at = [&] {
                std::size_t from = t.empty() ? 0 : below(t.size());
                while (from && !std::isspace(static_cast<unsigned char>(t[from - 1]))) --from;
                std::size_t to = from;
                while (to < t.size() && !std::isspace(static_cast<unsigned char>(t[to]))) ++to;
                return std::pair(from, to - from);
            };
            const auto [at, size] = token_at();
            switch (below(7)) {
            case 0: t.erase(at, size); break;
            case 1: t.insert(at, t.substr(at, size) + ' '); break;
            case 2: case 3: t.replace(at, size, odd[below(std::size(odd))]); break;
            case 4: { const auto word = t.substr(at, size); const auto [other, length] = token_at(); t.replace(other, length, word); break; }
            case 5: if (!t.empty()) t[below(t.size())] = char(below(256)); break;
            default: if (one_in(4)) t.resize(below(t.size() + 1)); else if (const auto digit = t.find_first_of("0123456789", 13); digit != std::string::npos) t[13] = char('0' + below(10)); break;
            }
        }
        read_text("damaged", t);
    }
    // Around the limit.
    const std::string whole = "ENGINE_SCENE 8 2 1 ENTITY 1 0 \"A\" 0 0 0 0 0 0 1 1 1 1 COMPONENTS 1 ATTACH 1 \"b\"", cut = whole.substr(0, whole.size() - 4), open = "ENGINE_SCENE 8 2 1 ENTITY 1 0";
    for (const auto &[first, last] : {std::pair<std::string, std::string>{whole, ""}, {whole, "x"}, {cut, " \"b\""}, {cut, " \"b"}, {open, " \"A\" 0 0"}, {open, "\"A"}, {open, "\""}})
        for (const std::size_t bytes : {max_scene_file_bytes - 1, max_scene_file_bytes, max_scene_file_bytes + 1, max_scene_file_bytes + 2}) {
            Padded source(first, bytes, last);
            std::istream in(&source);
            show_read("limit", read_scene(in));
        }
    return 0;
}
