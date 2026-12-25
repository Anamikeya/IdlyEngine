    // Where an instance of an instance set stands (Milestone 12, slice 2b). A renderable draws `count` instances; the
    // places `base` to `base + count - 1` of `slots` (R32F, 1024 a row) say which of the set's placements they are, so the
    // CPU can leave placements out by rewriting a few numbers. `placements` holds each one's matrix, three texels for its
    // three rows, 256 placements a row (RGBA32F). All three are `precision: high` in the materials: `base` counts through the
    // lists of every set, and a mobile GPU may hold a parameter of no stated precision in 16 bits.
    void place_instance(inout MaterialVertexInputs material) {
        highp int slot = materialParams.base + getInstanceIndex();
        highp int index = int(texelFetch(materialParams_slots, ivec2(slot % 1024, slot / 1024), 0).r + 0.5);
        highp ivec2 at = ivec2((index % 256) * 3, index / 256);
        highp vec4 r0 = texelFetch(materialParams_placements, at, 0);
        highp vec4 r1 = texelFetch(materialParams_placements, at + ivec2(1, 0), 0);
        highp vec4 r2 = texelFetch(materialParams_placements, at + ivec2(2, 0), 0);
        highp vec4 local = vec4(getPosition().xyz, 1.0);
        highp vec3 placed = vec3(dot(r0, local), dot(r1, local), dot(r2, local));
        material.worldPosition = mulMat4x4Float3(getWorldFromModelMatrix(), placed);
    #if defined(HAS_ATTRIBUTE_TANGENTS)
        // What Filament does with an entity's matrix: normals and tangents go through its cofactors, scaled down so that
        // none is longer than 1. (A mirrored placement's matrix has its mirroring in the renderable's transform instead,
        // where Filament turns the winding and the normals for it, so the determinant here is above 0.)
        highp vec3 c0 = cross(r1.xyz, r2.xyz), c1 = cross(r2.xyz, r0.xyz), c2 = cross(r0.xyz, r1.xyz);
        highp vec3 longest = c0 * c0 + c1 * c1 + c2 * c2; // Of the three columns, squared.
        highp float shrink = inversesqrt(max(longest.x, max(longest.y, longest.z)));
        c0 *= shrink;
        c1 *= shrink;
        c2 *= shrink;
        highp vec3 n;
        #if defined(MATERIAL_NEEDS_TBN)
            highp vec3 t;
            toTangentFrame(mesh_tangents, n, t);
            vertex_worldTangent.xyz = getWorldFromModelNormalMatrix() * vec3(dot(c0, t), dot(c1, t), dot(c2, t));
        #else
            toTangentFrame(mesh_tangents, n);
        #endif
        material.worldNormal = getWorldFromModelNormalMatrix() * vec3(dot(c0, n), dot(c1, n), dot(c2, n));
    #endif
    }
