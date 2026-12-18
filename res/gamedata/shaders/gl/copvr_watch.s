function normal(shader, t_base, t_second, t_detail)
	shader:begin("copvr_zones", "copvr_zones")
		:fog(false)
		:zb(true, true)
		:blend(false, blend.one, blend.zero)
end
