/* clang-format off */
#[vertex]

attribute highp vec3 vertex_attrib; // attrib:0
attribute vec4 color_attrib; // attrib:1

uniform highp mat4 mvp_matrix;

varying vec4 color_interp;

void main() {
	color_interp = color_attrib;
	gl_Position = mvp_matrix * vec4(vertex_attrib, 1.0);
}

#[fragment]

varying vec4 color_interp;

void main() {
	gl_FragColor = color_interp;
}

/* clang-format on */