function normal(shader, t_base, t_second, t_detail)
	shader:begin("copvr_wrist", "copvr_minimap")
		:fog(false)
		:zb(true, false)
		:blend(true, blend.srcalpha, blend.invsrcalpha)
	shader:sampler("s_base"):texture(t_base):clamp():f_linear()
end
