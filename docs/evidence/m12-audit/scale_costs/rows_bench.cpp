// Scratch: what drawing N hierarchy-like rows costs ImGui per frame, every row submitted vs clipped. Null backend, no window.
#include <imgui.h>
#include <imgui_impl_null.h>
#include <chrono>
#include <cstdio>
#include <string>
#include <vector>
using clk = std::chrono::steady_clock;
static double ms(clk::time_point a) { return std::chrono::duration<double, std::milli>(clk::now() - a).count(); }
static std::string sink;
static void mark(const std::string &s) { if (s.size() == 1) sink = s; } // The editor builds these strings per row.
static void row(int i, const std::string &name) {
    ImGuiTreeNodeFlags flags = ImGuiTreeNodeFlags_OpenOnArrow | ImGuiTreeNodeFlags_SpanAvailWidth | ImGuiTreeNodeFlags_AllowOverlap | ImGuiTreeNodeFlags_Leaf | ImGuiTreeNodeFlags_NoTreePushOnOpen;
    ImGui::TreeNodeEx(reinterpret_cast<void *>(static_cast<uintptr_t>(i + 1)), flags, "%s", name.c_str());
    mark("Row." + name); mark("RowAt." + std::to_string(i));
    ImGui::SameLine(); ImGui::TextDisabled(" static");
    ImGui::PushID(i);
    ImGui::SameLine(ImGui::GetContentRegionMax().x - 40); ImGui::SmallButton("E"); ImGui::SetItemTooltip("%s", ("Click to hide in the editor. With the selection: " + std::string("H")).c_str());
    mark("Eye." + name);
    ImGui::SameLine(); ImGui::SmallButton("L"); mark("Lock." + name);
    ImGui::PopID();
}
int main() {
    ImGui::CreateContext();
    ImGui_ImplNull_Init();
    ImGuiIO &io = ImGui::GetIO(); io.DisplaySize = {1920, 1080};
    std::printf("rows,all_rows_ms,clipped_ms\n");
    for (int n : {1000, 5000, 10000, 20000}) {
        std::vector<std::string> names; for (int i = 0; i < n; ++i) names.push_back("Piece_" + std::to_string(i));
        double all = 0, clipped = 0; constexpr int frames = 30;
        for (int mode = 0; mode < 2; ++mode)
            for (int f = 0; f < frames + 2; ++f) {
                ImGui_ImplNull_NewFrame(); io.DeltaTime = 1.f / 60;
                const auto t = clk::now();
                ImGui::NewFrame();
                ImGui::SetNextWindowSize({400, 900}); ImGui::Begin("Scene Hierarchy");
                ImGui::BeginChild("##tree");
                if (mode == 0) for (int i = 0; i < n; ++i) row(i, names[i]);
                else { ImGuiListClipper c; c.Begin(n); while (c.Step()) for (int i = c.DisplayStart; i < c.DisplayEnd; ++i) row(i, names[i]); }
                ImGui::EndChild(); ImGui::End();
                ImGui::Render();
                if (f >= 2) (mode == 0 ? all : clipped) += ms(t);
            }
        std::printf("%d,%.3f,%.3f\n", n, all / frames, clipped / frames);
    }
    ImGui_ImplNull_Shutdown(); ImGui::DestroyContext();
}
