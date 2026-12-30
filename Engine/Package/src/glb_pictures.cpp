// Taking the pictures out of a model (texture_cook.h). The model's JSON is read and written again whole, so every number of
// its meshes and clips reads back the same; its buffer keeps all bytes that anything but the pictures taken out uses.
#include <engine/package/texture_cook.h>
#include <engine/remote/json.h>
#include <algorithm>
#include <map>
#include <utility>

namespace engine::package {
namespace {
using remote::Json;

constexpr std::uint32_t glb_magic = 0x46546C67, json_chunk = 0x4E4F534A, bin_chunk = 0x004E4942;

std::uint32_t u32(std::span<const std::uint8_t> bytes, std::size_t at) {
    return std::uint32_t(bytes[at]) | std::uint32_t(bytes[at + 1]) << 8 | std::uint32_t(bytes[at + 2]) << 16 | std::uint32_t(bytes[at + 3]) << 24;
}
void put(std::vector<std::uint8_t> &out, std::uint32_t value) {
    for (int shift = 0; shift < 32; shift += 8) out.push_back(std::uint8_t(value >> shift));
}
std::optional<std::size_t> index_in(const Json &object, std::string_view key) {
    const auto *value = object.find(key);
    const auto number = value ? value->as_unsigned() : std::nullopt;
    return number ? std::optional<std::size_t>(std::size_t(*number)) : std::nullopt;
}
std::optional<std::vector<std::uint8_t>> from_base64(std::string_view text) {
    while (!text.empty() && text.back() == '=') text.remove_suffix(1);
    std::vector<std::uint8_t> out;
    out.reserve(text.size() * 3 / 4);
    std::uint32_t held = 0;
    int bits = 0;
    for (const char c : text) {
        const int digit = c >= 'A' && c <= 'Z' ? c - 'A' : c >= 'a' && c <= 'z' ? c - 'a' + 26 : c >= '0' && c <= '9' ? c - '0' + 52 : c == '+' ? 62 : c == '/' ? 63 : -1;
        if (digit < 0) return std::nullopt;
        held = held << 6 | std::uint32_t(digit);
        if ((bits += 6) >= 8) out.push_back(std::uint8_t(held >> (bits -= 8)));
    }
    return out;
}
// The buffer views that anything outside the list of images names, however deep: accessors, sparse ones, extensions.
void views_used(const Json &value, std::vector<bool> &used) {
    if (value.is_object() && !value.keys().empty())
        if (const auto view = index_in(value, "bufferView"); view && *view < used.size()) used[*view] = true;
    for (const auto &item : value.items()) views_used(item, used);
}
Json *member(Json &object, std::string_view key) { return object.is_object() ? object.find(key) : nullptr; }
} // namespace

Result<StrippedGlb> take_pictures_out(std::span<const std::uint8_t> glb, const std::function<std::string(const GlbPicture &, assets::TextureUse)> &place) {
    const auto bad = [](const std::string &why) { return fail(ErrorCode::ParseError, why); };
    // The file: a header, its JSON, its buffer.
    if (glb.size() < 20 || u32(glb, 0) != glb_magic || u32(glb, 4) != 2 || u32(glb, 8) < 20 || u32(glb, 8) > glb.size()) return bad("it is not a binary glTF 2.0 file");
    const std::size_t end = u32(glb, 8), json_size = u32(glb, 12);
    if (u32(glb, 16) != json_chunk || json_size > end - 20) return bad("its JSON is not where a binary glTF file has it");
    std::size_t bin_at = 0, bin_size = 0;
    if (const std::size_t next = 20 + json_size; next + 8 <= end) {
        if (u32(glb, next + 4) != bin_chunk || u32(glb, next) > end - next - 8) return bad("its second part is not a buffer");
        bin_at = next + 8;
        bin_size = u32(glb, next);
        if (bin_at + bin_size + 8 <= end) return bad("it has parts that are not known");
    }
    std::string text(reinterpret_cast<const char *>(glb.data()) + 20, json_size);
    while (!text.empty() && (text.back() == '\0' || text.back() == ' ')) text.pop_back();
    auto parsed = remote::parse_json(text, {std::size_t(64) << 20, 64});
    if (!parsed) return bad("its JSON cannot be read: " + parsed.error().message);
    auto &root = parsed.value();
    Json *images = member(root, "images"), *textures = member(root, "textures"), *materials = member(root, "materials");
    if (!images || !images->is_array() || images->size() == 0) return StrippedGlb{};
    static const Json none = Json::array();
    const Json *views = root.find("bufferViews");
    if (!views) views = &none;
    if (!views->is_array()) return bad("its list of buffer parts is not one");
    for (const auto &view : views->items())
        for (const char *key : {"byteOffset", "byteLength"})
            if (view.find(key) && !index_in(view, key)) return bad("a part of its buffer has no proper place");
    const auto *buffers = root.find("buffers");
    const bool own_buffer = buffers && buffers->is_array() && buffers->size() > 0 && !(*buffers)[0].find("uri");

    // Where each picture's bytes are; empty for one in an external file, which the importer refuses.
    std::vector<std::optional<GlbPicture>> pictures(images->size());
    std::vector<std::optional<std::size_t>> view_of(images->size());
    for (std::size_t i = 0; i < images->size(); ++i) {
        const auto &image = (*images)[i];
        GlbPicture picture;
        if (const auto *name = image.find("name")) picture.name = name->as_string();
        if (picture.name.empty()) picture.name = std::to_string(i);
        if (const auto view = index_in(image, "bufferView")) {
            if (*view >= views->size()) return bad("an image names a part of the buffer that is not there");
            const auto &v = (*views)[*view];
            const auto at = index_in(v, "byteOffset").value_or(0), size = index_in(v, "byteLength").value_or(0);
            if (!own_buffer || index_in(v, "buffer") != std::size_t{0} || size == 0 || at > bin_size || size > bin_size - at) continue;
            picture.offset = bin_at + at;
            picture.size = size;
            view_of[i] = view;
        } else if (const auto *uri = image.find("uri"); uri && uri->as_string().starts_with("data:")) {
            const auto &data = uri->as_string();
            const auto comma = data.find(',');
            auto bytes = comma == std::string::npos ? std::nullopt : from_base64(std::string_view(data).substr(comma + 1));
            if (!bytes || bytes->empty()) continue;
            picture.bytes = std::move(*bytes);
            picture.size = picture.bytes.size();
        } else continue;
        pictures[i] = std::move(picture);
    }

    // Each material's slots, as the importer reads them. The list of images is made anew: one for each picture and use that is
    // taken out, and one for each picture that stays for some use. A texture with two uses becomes two.
    const std::size_t texture_count = textures && textures->is_array() ? textures->size() : 0;
    std::vector<std::optional<std::size_t>> source_of(texture_count);
    for (std::size_t t = 0; t < texture_count; ++t)
        if (const auto source = index_in((*textures)[t], "source"); source && *source < images->size()) source_of[t] = source;
    using Use = std::pair<std::size_t, assets::TextureUse>;
    std::map<Use, std::size_t> image_for, texture_for;
    std::map<std::size_t, std::size_t> stayed;
    std::vector<bool> texture_taken(texture_count);
    Json now = Json::array();
    bool changed = false;
    const auto image_of = [&](std::size_t source, assets::TextureUse use) {
        if (const auto found = image_for.find({source, use}); found != image_for.end()) return found->second;
        const auto file = pictures[source] ? place(*pictures[source], use) : std::string{};
        std::size_t at = now.size();
        if (file.empty()) {
            if (const auto [there, added] = stayed.emplace(source, at); added) now.push((*images)[source]);
            else at = there->second;
        } else {
            Json image = Json::object();
            if (const auto *name = (*images)[source].find("name")) image.set("name", *name);
            image.set("uri", std::string(assets::packed_image_uri) + file);
            now.push(std::move(image));
            changed = true;
        }
        return image_for.emplace(Use{source, use}, at).first->second;
    };
    // A texture without its extensions, which only name pictures of kinds the engine cannot read, and its source as given.
    const auto texture_with = [&](std::size_t t, std::optional<std::size_t> image) {
        Json out = Json::object();
        const auto &from = (*textures)[t];
        for (std::size_t i = 0; from.is_object() && i < from.size(); ++i)
            if (from.key(i) != "source" && from.key(i) != "extensions") out.set(from.key(i), from[i]);
        if (image) out.set("source", std::uint64_t(*image));
        return out;
    };
    const auto slot = [&](Json *owner, const char *key, assets::TextureUse use) {
        Json *view = owner ? member(*owner, key) : nullptr;
        const auto texture = view ? index_in(*view, "index") : std::nullopt;
        if (!texture || *texture >= texture_count || !source_of[*texture]) return;
        auto found = texture_for.find({*texture, use});
        if (found == texture_for.end()) {
            auto made = texture_with(*texture, image_of(*source_of[*texture], use));
            std::size_t at = *texture;
            if (texture_taken[at]) {
                at = textures->size();
                textures->push(std::move(made));
            } else {
                texture_taken[at] = true;
                (*textures)[at] = std::move(made);
            }
            found = texture_for.emplace(Use{*texture, use}, at).first;
        }
        if (found->second != *texture) view->set("index", std::uint64_t(found->second));
    };
    if (materials && materials->is_array())
        for (std::size_t m = 0; m < materials->size(); ++m) {
            Json &material = (*materials)[m];
            if (Json *pbr = member(material, "pbrMetallicRoughness")) {
                slot(pbr, "baseColorTexture", assets::TextureUse::Color);
                slot(pbr, "metallicRoughnessTexture", assets::TextureUse::Mask);
            }
            slot(&material, "normalTexture", assets::TextureUse::Normal);
            slot(&material, "occlusionTexture", assets::TextureUse::Mask);
            slot(&material, "emissiveTexture", assets::TextureUse::Color);
        }
    if (!changed) return StrippedGlb{};
    for (std::size_t t = 0; t < texture_count; ++t)
        if (!texture_taken[t]) (*textures)[t] = texture_with(t, std::nullopt); // No slot the engine draws has it.

    // The buffer without what only pictures used that are gone. The views keep their numbers: a gone one is one byte of nothing.
    std::vector<bool> used(views->size()), gone(views->size());
    for (std::size_t i = 0; i < root.size(); ++i)
        if (root.key(i) != "images") views_used(root[i], used);
    views_used(now, used);
    for (const auto &view : view_of)
        if (view && !used[*view]) gone[*view] = true;
    struct Range {
        std::size_t from, to, at; // In the old buffer, and where it begins in the new one.
    };
    std::vector<Range> kept;
    for (std::size_t v = 0; v < views->size(); ++v) {
        const auto &view = (*views)[v];
        if (view.find("extensions")) return bad("its buffer is packed by an extension");
        if (gone[v] || !own_buffer || index_in(view, "buffer") != std::size_t{0}) continue;
        const auto at = index_in(view, "byteOffset").value_or(0), size = index_in(view, "byteLength").value_or(0);
        if (at > bin_size || size > bin_size - at) return bad("a part of its buffer is outside it");
        kept.push_back({at, at + size, 0});
    }
    std::ranges::sort(kept, {}, &Range::from);
    std::vector<Range> ranges; // Those that touch or overlap as one, as interleaved vertices may be.
    for (const auto &range : kept) {
        if (!ranges.empty() && range.from <= ranges.back().to) ranges.back().to = std::max(ranges.back().to, range.to);
        else ranges.push_back(range);
    }
    std::vector<std::uint8_t> bin;
    for (auto &range : ranges) {
        while (bin.size() % 16 != range.from % 16) bin.push_back(0); // Numbers stay where their size asks for.
        range.at = bin.size();
        bin.insert(bin.end(), glb.begin() + std::ptrdiff_t(bin_at + range.from), glb.begin() + std::ptrdiff_t(bin_at + range.to));
    }
    while (bin.empty() || bin.size() % 4) bin.push_back(0);
    if (own_buffer && views->size() > 0) {
        Json &list = *root.find("bufferViews");
        for (std::size_t v = 0; v < list.size(); ++v) {
            if (gone[v]) {
                list[v].set("byteOffset", 0);
                list[v].set("byteLength", 1);
            } else if (index_in(list[v], "buffer") == std::size_t{0}) {
                const auto at = index_in(list[v], "byteOffset").value_or(0);
                const auto range = std::find_if(ranges.begin(), ranges.end(), [&](const Range &r) { return at >= r.from && at <= r.to; });
                list[v].set("byteOffset", std::uint64_t(range->at + (at - range->from)));
            }
        }
    }
    if (own_buffer) (*root.find("buffers"))[0].set("byteLength", std::uint64_t(bin.size()));
    *root.find("images") = std::move(now);

    auto json = remote::to_json(root);
    while (json.size() % 4) json += ' ';
    StrippedGlb out;
    out.glb.reserve(28 + json.size() + bin.size());
    const bool with_buffer = bin_size > 0;
    put(out.glb, glb_magic);
    put(out.glb, 2);
    put(out.glb, std::uint32_t(20 + json.size() + (with_buffer ? 8 + bin.size() : 0)));
    put(out.glb, std::uint32_t(json.size()));
    put(out.glb, json_chunk);
    out.glb.insert(out.glb.end(), json.begin(), json.end());
    if (with_buffer) {
        put(out.glb, std::uint32_t(bin.size()));
        put(out.glb, bin_chunk);
        out.glb.insert(out.glb.end(), bin.begin(), bin.end());
    }
    return out;
}

} // namespace engine::package
