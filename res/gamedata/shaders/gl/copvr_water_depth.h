#if defined(USE_SOFT_WATER) && defined(NEED_SOFT_WATER)
// Forward and distortion use the same viewport and per-eye position view.
// Both G-buffer layouts store view Z in .z. Quest projection has clip W = view Z.
float copvrWaterDepth()
{
    float sceneZ = texelFetch(s_position, ivec2(gl_FragCoord.xy), 0).z;
    // Cleared pixels have no opaque bottom. Treat them as deep water, not
    // a shoreline at the camera, even if only one eye sees past the terrain.
    if (!(sceneZ > 0.0))
        return 10000.0;
    return max(sceneZ - 1.0 / gl_FragCoord.w, 0.0);
}
#endif
