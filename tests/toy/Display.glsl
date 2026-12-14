vec3 msDisplay(vec3 ray, sampler2D image) {
    return vec3(atOrigin(image).g * 0.25, 0.5 + 0.5 * ray.x, iChannelResolution[0].y / 48.0);
}
