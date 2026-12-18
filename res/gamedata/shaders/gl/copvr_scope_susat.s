function normal(shader, t_base, t_second, t_detail)
	shader:begin("copvr_scope", "copvr_scope")
		:fog(false)
		:zb(true, false)
		:blend(true, blend.srcalpha, blend.invsrcalpha)
	shader:sampler("s_base"):texture(t_base):clamp():f_linear()
	shader:sampler("s_reticle"):texture("ui\\copvr\\overlay_sdf_susat"):clamp():f_trilinear()
end
