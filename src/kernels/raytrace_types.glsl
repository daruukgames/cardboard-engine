struct RtNode {
    vec4 bmin; /* xyz bounds, w = left child or first triangle (uint bits) */
    vec4 bmax; /* xyz bounds, w = right child or 0x80000000|count (uint bits) */
};

struct RtTri {
    vec4 p0;
    vec4 e1;
    vec4 e2;
    uvec4 meta0; /* oct normal 0, oct normal 1, oct normal 2, material index */
    uvec4 meta1; /* packed half2 UV 0, UV 1, UV 2, padding */
};

struct RtMaterial {
    vec4 tint;           /* rgb tint, a = tint alpha */
    vec4 emissive_rough; /* rgb emissive, a = roughness */
    vec4 props;          /* x metallic, y texture layer, z alpha cutoff */
};

struct RtHit {
    float t;
    float u;
    float v;
    int tri;
};
