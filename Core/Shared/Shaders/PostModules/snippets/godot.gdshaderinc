uniform sampler2D libera_screen : hint_screen_texture, repeat_disable, filter_linear;
// #556, from the LiberaPostProcessController: xy the vector of the radial blur, z the depth of the blast, w that of the scene.
uniform sampler2D libera_radial_blur : repeat_disable, filter_linear;
