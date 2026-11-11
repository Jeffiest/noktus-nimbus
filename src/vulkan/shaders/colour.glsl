// The sRGB curve both ways, as the standard has it, carried on past 1 for light brighter than white. Negative light has no encoding, and counts as none.
vec3 Decode(vec3 encoded) {
    const vec3 c = max(encoded, vec3(0.0));
    return mix(pow((c + 0.055) / 1.055, vec3(2.4)), c / 12.92, lessThanEqual(c, vec3(0.04045)));
}

vec3 Encode(vec3 light) {
    const vec3 c = max(light, vec3(0.0));
    return mix(1.055 * pow(c, vec3(1.0 / 2.4)) - 0.055, c * 12.92, lessThanEqual(c, vec3(0.0031308)));
}
