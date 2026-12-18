#include "common.h"
#include "iostructs\v_tl.h"

v2p_TL _main(v_TL I)
{
	v2p_TL O;
	O.HPos = mul(m_WVP, float4(I.P.xyz, 1.0));
	O.Tex0 = I.Tex0;
	float4 bytes = floor(unpack_D3DCOLOR(I.Color) * 255.0 + 0.5);
	float2 tube = float2(bytes.r + bytes.g * 256.0, bytes.b + bytes.a * 256.0) * (16.0 / 65535.0) - 8.0;
	O.Color = float4(tube.x, tube.y, 0.0, 1.0);
	return O;
}
