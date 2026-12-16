#version 450

#if __VERSION__ >= 450
layout(location = 0) in vec2 v_texcoord;
layout(location = 0) out vec4 fragColor;
layout(std140, binding = 0) uniform Params {
	vec4 field[16];
};
#else
uniform vec4 field[16];
#endif

vec3 spot(vec3 c, vec2 uv, vec4 shape, vec3 color, float alpha) {
	float d = length((uv - shape.xy) * shape.zw);
	float k = (d < 0.35)
		? mix(1., 0.55, d / 0.35)
		: max(0., 0.55 - 0.55 * (d - 0.35) / 0.35);
	return mix(c, color, alpha * k);
}

vec3 pick(float k) {
	k = mod(k, 4.);
	if (k < 0.5) return field[5].rgb;
	if (k < 1.5) return field[6].rgb;
	if (k < 2.5) return field[7].rgb;
	return field[8].rgb;
}

vec3 orbit(vec3 c, vec2 uv, vec4 shape, float index) {
	vec2 delta = (uv - shape.xy) * vec2(1., field[0].y / field[0].x);
	float k = shape.w * (1. - smoothstep(0., 1., length(delta) * shape.z));
	float base = floor(field[0].z);
	float part = fract(field[0].z);
	c = mix(c, pick(index + base), k * (1. - part));
	if (part > 0.003) {
		c = mix(c, pick(index + base + 1.), k * part);
	}
	return c;
}

vec4 backdrop(vec2 uv) {
	vec2 size = field[0].xy;
	float presence = field[0].w;
	vec3 bg = field[1].rgb;
	vec3 accent = field[2].rgb;
	vec3 tonal = field[3].rgb;
	vec2 cover = field[4].xy;
	vec3 c = bg;
	if (field[1].w > 0.5) {
		vec2 scale = size / (max(size.x, size.y) * 0.55);
		float a = length((uv - cover) * scale);
		float b = length((uv - vec2(0.9, 0.15)) * scale);
		float d = length((uv - vec2(0.15, 0.95)) * scale);
		c = mix(c, accent, 0.12 * max(0., 1. - a));
		c = mix(c, mix(accent, tonal, 0.5), 0.07 * max(0., 1. - b));
		c = mix(c, tonal, 0.12 * max(0., 1. - d));
	}
	float k = field[4].w;
	if (k > 0.) {
		c = spot(c, uv, field[13], field[5].rgb, 0.5 * k);
		c = spot(c, uv, field[14], field[6].rgb, 0.45 * k);
		c = spot(c, uv, field[15], field[7].rgb, 0.38 * k);
	}
	if (presence > 0.003) {
		c = orbit(c, uv, field[9], 0.);
		c = orbit(c, uv, field[10], 1.);
		c = orbit(c, uv, field[11], 2.);
		c = orbit(c, uv, field[12], 3.);
		float pulse = field[2].w;
		float bloom = field[3].w;
		if (pulse > 0.003) {
			float d = length((uv - cover) * size) / (0.7 * size.x * (1. + pulse * 0.12));
			c = mix(c, pick(floor(field[0].z)), pulse * 0.14 * presence * (1. - smoothstep(0., 1., d)));
		}
		if (bloom > 0.003) {
			float d = length((uv - vec2(0.5, 0.42)) * size) / (size.x * ((1. - bloom) * 0.9 + 0.6));
			c = mix(c, mix(field[5].rgb, vec3(1.), 0.45), bloom * 0.5 * presence * (1. - smoothstep(0., 1., d)));
		}
		float s = clamp((uv.y - 0.52) / 0.48, 0., 1.);
		c = mix(c, bg, 0.718 * presence * s);
	}
	float noise = fract(52.9829189 * fract(dot(floor(uv * size), vec2(0.06711056, 0.00583715))));
	return vec4(clamp(c + (noise - 0.5) / 255., 0., 1.), 1.);
}

#if __VERSION__ >= 450
void main() {
	fragColor = backdrop(v_texcoord);
}
#endif
