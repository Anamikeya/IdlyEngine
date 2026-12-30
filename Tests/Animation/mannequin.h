#pragma once

// The mannequin of the templates and games (CC0, 53 joints, 46 clips) as the action layer needs it (Milestone 14, slice 1b):
// what its character file will say. Measured in animation_tests, drawn by action_stills.
#include <engine/animation/animation.h>
#include <engine/animation/character_rig.h>
#include <engine/assets/importers.h>

#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <memory>
#include <vector>

namespace engine::test {

inline animation::CharacterSpec mannequin_spec()
{
	animation::CharacterSpec spec;
	spec.upper_body = "DEF-spine.001";
	spec.left.upper = "DEF-upper_arm.L";
	spec.left.fore = "DEF-forearm.L";
	spec.left.hand = "DEF-hand.L";
	spec.left.bend_axis = {-1, 0, 0};
	spec.left.palm = {0.032f, 0.092f, 0.005f}; // Inside the closed fist of its idle, 0.10 m from the wrist.
	spec.left.fingers = {0, 1, 0};
	spec.left.palm_faces = {1, 0, 0};
	return spec;
}

struct Mannequin {
	std::shared_ptr<assets::MeshData> model;
	std::shared_ptr<const animation::Rig> rig;
	std::shared_ptr<const animation::ClipSet> clips;
	std::shared_ptr<const animation::CharacterRig> character;
	explicit operator bool() const { return character != nullptr; }
};

// Empty when the model is not there (tests run on a phone without the repository) or cannot be read.
inline Mannequin load_mannequin(const std::filesystem::path& file)
{
	Mannequin out;
	std::ifstream in(file, std::ios::binary);
	if (!in || !assets::gltf_import_available()) {
		return out;
	}
	const std::vector<std::uint8_t> bytes{std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
	auto mesh = assets::import_glb(bytes);
	if (!mesh) {
		return out;
	}
	out.model = std::make_shared<assets::MeshData>(std::move(mesh.value()));
	auto rig = animation::Rig::build(out.model->skin);
	if (!rig) {
		return out;
	}
	out.rig = rig.value();
	auto clips = animation::ClipSet::build(out.rig, out.model->skin, out.model->clips);
	auto character = animation::CharacterRig::build(out.rig, mannequin_spec());
	if (clips && character) {
		out.clips = clips.value();
		out.character = character.value();
	}
	return out;
}

} // namespace engine::test
