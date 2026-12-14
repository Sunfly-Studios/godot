/* clang-format off */
#[modes]

mode_default =

#[specializations]

// Not needed

#[vertex]

attribute vec2 a_pos; // attrib:0
varying vec2 v_uv;

void main() {
	v_uv = a_pos * 0.5 + 0.5;
	gl_Position = vec4(a_pos, 0.0, 1.0);
}

#[fragment]

uniform sampler2D u_tex; // texunit:0

varying vec2 v_uv;

void main() {
	gl_FragColor = texture2D(u_tex, v_uv);
}

/* clang-format on */
