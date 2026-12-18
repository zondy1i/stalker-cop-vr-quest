function normal(shader, t_base, t_second, t_detail)
	shader:begin("copvr_wrist", "copvr_wrist")
		:fog(false)
		:zb(true, true)
		:blend(false, blend.one, blend.zero)
	shader:sampler("s_base"):texture(t_base):wrap():f_trilinear()
end
