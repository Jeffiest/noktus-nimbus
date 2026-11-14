// Shared by the bloom passes: what they're pushed.

layout(push_constant) uniform Bloom {
    float threshold; // light from here up blooms, in the scene's linear light, white being 1...
    float knee;      // ...easing in over this much either side of it
    float strength;  // how much of what's gathered is added (bloom_up: 1 between levels, the bloom's strength onto the screen)
    float first;     // bloom_down: 1 for the first, from the screen: what's to bloom picked out, and lone bright pixels kept from flickering; 2 the
                     // same from a screen holding the display's encoding, decoded as it's read
} bloom_;
