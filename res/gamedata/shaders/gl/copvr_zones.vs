#include "common.h"
#include "iostructs\v_tl0uv.h"

v2p_TL0uv _main(v_TL0uv I)
{
	v2p_TL0uv O;
	O.HPos = mul(m_WVP, float4(I.P.xyz, 1.0));
	O.Color = unpack_D3DCOLOR(I.Color);
	return O;
}
