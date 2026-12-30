#pragma once
#include <engine/renderer/RenderSnapshot.hpp>
#include <engine/assets/asset_types.h>
#include <array>
#include <chrono>
#include <filesystem>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>
struct ImDrawData;
namespace engine::renderer {
class ResourceRegistry;
// The Filament materials the renderer loads from the folder it is given, all of them at start: a game's package carries
// them in materials\ beside the player (Milestone 7).
inline constexpr std::array<std::string_view, 14> material_files{"ui.filamat", "grid.filamat", "selection_mask.filamat", "selection_mask_instanced.filamat",
                                                                 "selection_outline.filamat",
                                                                 "pbr_opaque.filamat", "pbr_masked.filamat", "pbr_transparent.filamat",
                                                                 "pbr_instanced_opaque.filamat", "pbr_instanced_masked.filamat", "pbr_instanced_transparent.filamat",
                                                                 "particle_add.filamat", "particle_transparent.filamat", "crowd.filamat"};
// What the renderer holds, for diagnostics and leak checks.
struct RendererStats {
    std::size_t objects = 0, parts = 0, lights = 0; // `parts` is the primitives submitted before culling.
    std::size_t skinned = 0, posed = 0;             // Objects drawn with bones, and those of them in a pose other than rest.
    // Instance sets (Milestone 12): how many are held, their placements, and how many of those the latest frame drew for
    // the camera and into shadow maps. `instance_renderables` is what they are to Filament: one for the camera and one for
    // shadows a tile, of a mesh with levels of detail one for each level with
    // something to draw. `instance_draws` counts the parts of those with something to draw. `instance_uploads` counts the
    // writes to their textures so far: none in a frame where neither a set nor what it shows changed.
    std::size_t instance_sets = 0, instances = 0, instances_drawn = 0, instances_casting = 0;
    std::size_t instance_renderables = 0, instance_draws = 0;
    std::uint64_t instance_uploads = 0;
    // Triangles (Milestone 12, slice 3), before Filament culls whole renderables: of the levels of detail drawn, and `_full`
    // what the same would take in full detail. An object's count once, though it may cast shadows too; a set's shadows
    // once, though each shadow map they reach (the sun has up to 4) draws them again: shadows weigh more than here in what is drawn. Crowds are not counted.
    std::uint64_t object_triangles = 0, object_triangles_full = 0;
    std::uint64_t instance_triangles = 0, instance_triangles_full = 0;
    std::uint64_t instance_shadow_triangles = 0, instance_shadow_triangles_full = 0;
    std::uint64_t level_switches = 0;                // Times something drawn changed its level so far.
    std::size_t renderables = 0;                     // All in the viewport's scene, whatever they are for.
    std::size_t particle_batches = 0, particles = 0; // Drawn in the latest frame.
    std::size_t crowds = 0, crowd_instances = 0;     // Drawn in the latest frame (Milestone 9).
    std::size_t meshes = 0, textures = 0;           // Asset resources on the GPU, not built-ins.
    std::size_t material_instances = 0;
    std::uint64_t environment_builds = 0;           // IBL rebuilds so far.
    double gpu_frame_ms = 0;                        // Of the latest finished frame; 0 when the driver does not say.
    // Times the latest frame handed its commands to Filament early, its bone and object data being more than the
    // command stream takes in one batch (Milestone 12 limits, issue 1). 0 normally; each one can wait for the GPU.
    std::size_t stream_flushes = 0;
    // Bytes of what this renderer keeps on the GPU (Milestone 14, slice 0), counted by the formats and sizes it asked for:
    // `texture_bytes` the assets' images with their mips, `mesh_bytes` their vertices and indices, `target_bytes` what is drawn
    // into (the viewport, the outline's mask, the preview), `other_bytes` the rest (the sky and its light, where instances,
    // crowds and particles stand, thumbnails, the UI's font, built-in shapes). What Filament keeps for itself (the picture
    // before tone mapping, shadow maps, its own buffers) and the window's images cannot be counted here: the system's own
    // numbers (Task Manager, dumpsys meminfo) are higher by those.
    std::size_t texture_bytes = 0, mesh_bytes = 0, target_bytes = 0, other_bytes = 0;
    std::size_t gpu_bytes() const { return texture_bytes + mesh_bytes + target_bytes + other_bytes; }
};
// The families of compressed textures the graphics driver takes, as colours and as data alike.
struct TextureFormats {
    bool astc = false; // Phones: ASTC, 4x4 to 12x12 texels a block of 16 bytes.
    bool etc2 = false; // Phones: ETC2 and EAC.
    bool bc1_bc3 = false, bc5 = false, bc7 = false; // Desktops: S3TC, RGTC and BPTC.
    bool operator==(const TextureFormats &) const = default;
};
// "ASTC yes, ETC2 yes, BC1 and BC3 no, BC5 no, BC7 no".
inline std::string describe(const TextureFormats &f) {
    const auto says = [](const char *name, bool taken) { return std::string(name) + (taken ? " yes" : " no"); };
    return says("ASTC", f.astc) + ", " + says("ETC2", f.etc2) + ", " + says("BC1 and BC3", f.bc1_bc3) + ", " + says("BC5", f.bc5) + ", " + says("BC7", f.bc7);
}
// An asset's share of the GPU's memory: a texture's, or a model's with the images inside it.
struct AssetBytes {
    assets::AssetId id;
    assets::AssetType type = assets::AssetType::Unknown;
    std::size_t bytes = 0;
};
// What is timed of a picture (Milestone 14, slice 0; picture_timing.h in Engine/Player times with it).
enum class PicturePart : std::uint8_t {
    Scene, // The scene alone: shadows and surfaces, no last steps (tone mapping, bloom, edge smoothing, stretching).
    Whole, // All a frame draws: the outline when something is outlined, the scene, its last steps, stretched, the UI over it.
};
struct PictureBatch {
    double seconds = 0;        // From an idle GPU to an idle GPU.
    double thread_seconds = 0; // Processor time of the thread that asked for the pictures.
};
// Desktop host boundary only; never include this in ECS components or scene files.
// UI uses an opaque texture token, not a Filament resource handle.
class DesktopRenderer {
    struct Impl;
    std::unique_ptr<Impl> impl_;
public:
    DesktopRenderer(void *native_window, const std::filesystem::path &materials);
    ~DesktopRenderer();
    DesktopRenderer(const DesktopRenderer &) = delete;
    DesktopRenderer &operator=(const DesktopRenderer &) = delete;
    void resize_viewport(unsigned width, unsigned height);
    // Waits for the display's refresh before showing a frame, or not. Until a host calls it, the driver decides.
    void set_vsync(bool on);
    // The viewport's image, with the selection outline (RenderObject::outline) drawn over it.
    std::uint64_t viewport_texture() const;
    // Edge smoothing of the scene: MSAA samples (1 for none, 2, 4) and FXAA over it. 4 and FXAA at first; a phone
    // can rarely afford both.
    void set_antialiasing(unsigned msaa_samples, bool fxaa);
    // How early coarser levels of detail are drawn (Milestone 12, slice 3): a level may stray from its model by this
    // times level_error_pixels (LevelsOfDetail.hpp). 0 draws every model in full; at most 64; default_level_bias at first.
    void set_level_bias(double bias);
    // How far the selection outline reaches beyond a silhouette, in framebuffer pixels: 1 to 8, 2 at first.
    void set_outline_width(float pixels);
    // The colour around RenderObject::outline Primary, red, green and blue as a screen has them, 0 to 1 (Milestone 14).
    void set_outline_color(float r, float g, float b);
    // Uploads the frame's assets from the registry on first use, and frees those no object uses any more.
    // An object whose handle has gone stale (a frame older than a reload) is skipped for that frame.
    bool render(const FrameSnapshot &, const ResourceRegistry &, ImDrawData *, unsigned width, unsigned height);
    // Puts what a frame needs on the GPU before it is drawn, a part at a time (Milestone 14, slice 6c): the sky's light, its
    // meshes and images, and the shaders its surfaces use, which are compiled while the caller goes on drawing. Takes about
    // `budget`, waiting for the driver, or as long as one thing takes. Says how far it is, 0 to 1; call it again with the same
    // frame until it says 1, with no render() between: that would free what the frame it draws does not use.
    double prepare(const FrameSnapshot &, const ResourceRegistry &, std::chrono::nanoseconds budget);
    // Draws the UI alone, for a loading screen: the scene stays as it is, and the viewport's image as render() left it.
    bool render_ui(ImDrawData *, unsigned width, unsigned height);
    // Assets the GPU could not take since the last call (an image above the size limit), for the host to report.
    std::vector<std::string> take_issues();
    // Draws the frame `count` times in a row, offscreen, and says how long that took: the way AI_Filament, the research
    // lab, times pictures, so that the numbers compare. Nothing is shown and no display is waited for. The assets are
    // uploaded and the GPU is idle before the clock starts, and it stops when the GPU is done; at most 4 pictures are under way
    // at once, as in a game. The scene is drawn at resize_viewport()'s size, a whole picture at width x height.
    PictureBatch time_pictures(const FrameSnapshot &, const ResourceRegistry &, ImDrawData *, unsigned width, unsigned height, PicturePart, unsigned count);
    // Frees what time_pictures() drew into, which stats() counts until then. For when the last picture is timed.
    void end_timing();
    TextureFormats texture_formats() const;
    // Synchronous diagnostic readback of the whole window (RGBA8, rows top to bottom); acceptance runs only.
    std::vector<std::uint8_t> readback(unsigned width, unsigned height);
    void capture(const std::filesystem::path &ppm, unsigned width, unsigned height);
    // The viewport's image as the last render() drew it, without the UI (RGBA8, rows top to bottom, at the viewport's
    // size), read from its own offscreen target: so it works for a window that is never shown, whose own pixels are
    // undefined. Empty when Filament skipped the frame (the GPU is behind); call again.
    std::vector<std::uint8_t> readback_viewport();
    // The same with what the last render() drew over it (its ImDrawData), at that size: the UI into a target of its own, as a
    // hidden window's pixels are undefined (Milestone 14). Empty when Filament skipped the frame; call again.
    std::vector<std::uint8_t> readback_with_ui(unsigned width, unsigned height);
    // The UI alone, as the last render_ui() was given it, over whatever the viewport's image has. Empty: call again.
    std::vector<std::uint8_t> readback_ui(unsigned width, unsigned height);
    // The size readback_viewport() reads, in pixels: what resize_viewport() asked for last.
    std::pair<unsigned, unsigned> viewport_extent() const;
    // Draws one material on a sphere for the next render(); the token shows it in the UI. Zero handle: no preview.
    void set_material_preview(MaterialHandle);
    std::uint64_t preview_texture() const;
    // An asset's picture for the UI, at once, and kept until another is asked for or none (a zero handle). Texture 0: there is none.
    struct UiPicture { std::uint64_t texture = 0; unsigned width = 0, height = 0; };
    UiPicture ui_picture(TextureHandle, const ResourceRegistry &);
    // ---- Thumbnails: small images kept on the GPU, by a key the host chooses ----
    // Draws a mesh with a material (builtin_lit: its own) during a later render(), one a frame. Replaces any older one.
    void request_thumbnail(std::uint64_t key, MeshHandle, MaterialHandle);
    // An image given as RGBA8, rows top to bottom.
    void set_thumbnail_image(std::uint64_t key, const std::vector<std::uint8_t> &rgba, unsigned width, unsigned height);
    struct Thumbnail { std::uint64_t texture = 0; bool flipped = false; };
    // Texture zero until it exists. `flipped`: drawn into, so its rows run bottom to top.
    Thumbnail thumbnail(std::uint64_t key) const;
    void forget_thumbnail(std::uint64_t key);
    RendererStats stats() const;
    // The assets that take the most of the GPU's memory, largest first, at most `count`.
    std::vector<AssetBytes> largest_assets(const ResourceRegistry &, std::size_t count) const;
    std::size_t object_count() const;
    // Scene lights currently mirrored; the built-in editor lights are used only while this is zero.
    std::size_t light_count() const;
    // Assets currently on the GPU: meshes (models only, not built-ins) and standalone textures.
    std::size_t asset_mesh_count() const;
    std::size_t asset_texture_count() const;
};
} // namespace engine::renderer
