    // The surface of pbr.mat and pbr_instanced.mat: an entity and a placement of an instance set look the same.
    void material(inout MaterialInputs material) {
        // Mesh UVs have v = 0 at an image's first row, and that row is v = 0 in the texture too.
        highp vec2 uv = getUV0() * materialParams.uvScale;
        vec4 mapped = texture(materialParams_normalMap, uv);
        vec3 normal = mapped.xyz * 2.0 - 1.0;
        if (materialParams.normalIn != 0) {
            // Compressed, x and y alone: in red and alpha as ASTC, in red and green as BC5 (block_texture.h).
            normal.xy = (materialParams.normalIn == 1 ? mapped.ra : mapped.rg) * 2.0 - 1.0;
            normal.z = sqrt(max(1.0 - dot(normal.xy, normal.xy), 0.0));
        }
        normal.xy *= materialParams.normalScale;
        // Filament's tangent frame is not normalized, and a non-uniform scale makes its axes very different lengths, which
        // would flatten the map on a long wall. Dividing by the lengths gives the same frame as unit axes would.
        highp mat3 frame = getWorldTangentFrame();
        material.normal = normal / vec3(length(frame[0]), length(frame[1]), length(frame[2]));
        prepareMaterial(material);
        vec4 base = materialParams.baseColor * texture(materialParams_baseColorMap, uv);
        #if defined(BLEND_MODE_TRANSPARENT)
            base.rgb *= base.a; // Filament blends premultiplied.
        #endif
        material.baseColor = base;
        vec4 metallicRoughness = texture(materialParams_metallicRoughnessMap, uv);
        material.roughness = materialParams.roughness * metallicRoughness.g;
        material.metallic = materialParams.metallic * metallicRoughness.b;
        material.ambientOcclusion = 1.0 + materialParams.occlusionStrength * (texture(materialParams_occlusionMap, uv).r - 1.0);
        // Alpha 0: not scaled by the camera's exposure, as in gltfio, so emissive reads the same indoors and outdoors.
        material.emissive = vec4(materialParams.emissive * texture(materialParams_emissiveMap, uv).rgb, 0.0);
    }
