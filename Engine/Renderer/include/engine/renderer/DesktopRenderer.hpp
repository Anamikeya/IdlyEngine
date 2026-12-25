#pragma once
#include <engine/renderer/RenderSnapshot.hpp>
#include <array>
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
    // Uploads the frame's assets from the registry on first use, and frees those no object uses any more.
    // An object whose handle has gone stale (a frame older than a reload) is skipped for that frame.
    bool render(const FrameSnapshot &, const ResourceRegistry &, ImDrawData *, unsigned width, unsigned height);
    // Assets the GPU could not take since the last call (an image above the size limit), for the host to report.
    std::vector<std::string> take_issues();
    // Synchronous diagnostic readback of the whole window (RGBA8, rows top to bottom); acceptance runs only.
    std::vector<std::uint8_t> readback(unsigned width, unsigned height);
    void capture(const std::filesystem::path &ppm, unsigned width, unsigned height);
    // The viewport's image as the last render() drew it, without the UI (RGBA8, rows top to bottom, at the viewport's
    // size), read from its own offscreen target: so it works for a window that is never shown, whose own pixels are
    // undefined. Empty when Filament skipped the frame (the GPU is behind); call again.
    std::vector<std::uint8_t> readback_viewport();
    // The size readback_viewport() reads, in pixels: what resize_viewport() asked for last.
    std::pair<unsigned, unsigned> viewport_extent() const;
    // Draws one material on a sphere for the next render(); the token shows it in the UI. Zero handle: no preview.
    void set_material_preview(MaterialHandle);
    std::uint64_t preview_texture() const;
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
    std::size_t object_count() const;
    // Scene lights currently mirrored; the built-in editor lights are used only while this is zero.
    std::size_t light_count() const;
    // Assets currently on the GPU: meshes (models only, not built-ins) and standalone textures.
    std::size_t asset_mesh_count() const;
    std::size_t asset_texture_count() const;
};
} // namespace engine::renderer
