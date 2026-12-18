#include "common.h"
#include "iostructs\v_tl.h"

v2p_TL _main(v_TL I)
{
	v2p_TL O;
	O.HPos = mul(m_WVP, float4(I.P.xyz, 1.0));
	O.Tex0 = I.Tex0;
	O.Color = unpack_D3DCOLOR(I.Color);
	return O;
}
