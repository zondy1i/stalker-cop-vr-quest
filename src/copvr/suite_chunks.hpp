#pragma once
// Audited ESSL slices. Replacement is allowed only after a unique token
// match and the feature checks in suite_shader.hpp. See specialize.py.
namespace copvr::suite::chunks {
inline constexpr char terrain[]=R"ESSL(mediump float4	dt	= float4(0.0);
	if (mask_t.r > 0.004) dt += textureGrad(s_dt_r, I.tcdbump, ddxBump, ddyBump) * mask_t.r;
	if (mask_t.g > 0.004) dt += textureGrad(s_dt_g, I.tcdbump, ddxBump, ddyBump) * mask_t.g;
	if (mask_t.b > 0.004) dt += textureGrad(s_dt_b, I.tcdbump, ddxBump, ddyBump) * mask_t.b;
	if (mask_t.a > 0.004) dt += textureGrad(s_dt_a, I.tcdbump, ddxBump, ddyBump) * mask_t.a;
		D.rgb	= 2.0*D.rgb*dt.rgb	 ;

  # ifdef USE_4_BUMP
	mediump float3	mixN	= float3(0.0);
	mediump float	mixG	= 0.0;
	if (mask_t.r > 0.004) { mediump float4 n_Rt = textureGrad(s_dn_r, I.tcdbump, ddxBump, ddyBump).wzyx; mixN += (n_Rt.xyz - 0.5) * mask_t.r; mixG += n_Rt.w * mask_t.r; }
	if (mask_t.g > 0.004) { mediump float4 n_Gt = textureGrad(s_dn_g, I.tcdbump, ddxBump, ddyBump).wzyx; mixN += (n_Gt.xyz - 0.5) * mask_t.g; mixG += n_Gt.w * mask_t.g; }
	if (mask_t.b > 0.004) { mediump float4 n_Bt = textureGrad(s_dn_b, I.tcdbump, ddxBump, ddyBump).wzyx; mixN += (n_Bt.xyz - 0.5) * mask_t.b; mixG += n_Bt.w * mask_t.b; }
	if (mask_t.a > 0.004) { mediump float4 n_At = textureGrad(s_dn_a, I.tcdbump, ddxBump, ddyBump).wzyx; mixN += (n_At.xyz - 0.5) * mask_t.a; mixG += n_At.w * mask_t.a; }
)ESSL";
inline constexpr char paired[]=R"ESSL(#ifdef USE_4_BUMP
mediump float4	dt	= float4(0.0);
mediump float3	mixN	= float3(0.0);
mediump float	mixG	= 0.0;
if (mask_t.r > 0.004) {
 dt += textureGrad(s_dt_r, I.tcdbump, ddxBump, ddyBump) * mask_t.r;
mediump float4 n_Rt = textureGrad(s_dn_r, I.tcdbump, ddxBump, ddyBump).wzyx; mixN += (n_Rt.xyz - 0.5) * mask_t.r; mixG += n_Rt.w * mask_t.r; }
if (mask_t.g > 0.004) {
 dt += textureGrad(s_dt_g, I.tcdbump, ddxBump, ddyBump) * mask_t.g;
mediump float4 n_Gt = textureGrad(s_dn_g, I.tcdbump, ddxBump, ddyBump).wzyx; mixN += (n_Gt.xyz - 0.5) * mask_t.g; mixG += n_Gt.w * mask_t.g; }
if (mask_t.b > 0.004) {
 dt += textureGrad(s_dt_b, I.tcdbump, ddxBump, ddyBump) * mask_t.b;
mediump float4 n_Bt = textureGrad(s_dn_b, I.tcdbump, ddxBump, ddyBump).wzyx; mixN += (n_Bt.xyz - 0.5) * mask_t.b; mixG += n_Bt.w * mask_t.b; }
if (mask_t.a > 0.004) {
 dt += textureGrad(s_dt_a, I.tcdbump, ddxBump, ddyBump) * mask_t.a;
mediump float4 n_At = textureGrad(s_dn_a, I.tcdbump, ddxBump, ddyBump).wzyx; mixN += (n_At.xyz - 0.5) * mask_t.a; mixG += n_At.w * mask_t.a; }
D.rgb	= 2.0*D.rgb*dt.rgb	 ;
)ESSL";
inline constexpr char bump[]=R"ESSL(surface_bumped sload_i( p_bumped I)
{
	surface_bumped	S;
   
	UpdateTC(I);	//	All kinds of parallax are applied here.

	float4 	Nu	= tex2D( s_bump, I.tcdh );		// IN:	normal.gloss
	float4 	NuE	= tex2D( s_bumpX, I.tcdh);		// IN:	normal_error.height

	S.base		= tbase(I.tcdh);				//	IN:  rgb.a
	S.normal	= Nu.wzy + (NuE.xyz - 1.0);	//	(Nu.wzyx - 0.5) + (E-0.5)
	S.gloss		= Nu.x*Nu.x;					//	S.gloss = Nu.x*Nu.x;
	S.height	= NuE.z;
	//S.height	= 0;

#ifdef        USE_TDETAIL
#ifdef        USE_TDETAIL_BUMP
	float4 NDetail		= tex2D( s_detailBump, I.tcdbump);
	float4 NDetailX		= tex2D( s_detailBumpX, I.tcdbump);
	S.gloss				= S.gloss * NDetail.x * 2.0;
	//S.normal			+= NDetail.wzy-0.5;
	S.normal			+= NDetail.wzy + NDetailX.xyz - 1.0; //	(Nu.wzyx - 0.5) + (E-0.5)

	float4 detail		= tex2D( s_detail, I.tcdbump);
	S.base.rgb			= S.base.rgb * detail.rgb * 2.0;

//	S.base.rgb			= float3(1,0,0);
#else        //	USE_TDETAIL_BUMP
	float4 detail		= tex2D( s_detail, I.tcdbump);
	S.base.rgb			= S.base.rgb * detail.rgb * 2.0;
	S.gloss				= S.gloss * detail.w * 2.0;
#endif        //	USE_TDETAIL_BUMP
#endif

	return S;
)ESSL";
inline constexpr char scheduled[]=R"ESSL(surface_bumped sload_i( p_bumped I)
{
	surface_bumped	S;
   
		float4 NDetail		= tex2D( s_detailBump, I.tcdbump);
	float4 NDetailX		= tex2D( s_detailBumpX, I.tcdbump);
	float4 detail		= tex2D( s_detail, I.tcdbump);
 UpdateTC(I);	//	All kinds of parallax are applied here.

	float4 	Nu	= tex2D( s_bump, I.tcdh );		// IN:	normal.gloss
	float4 	NuE	= tex2D( s_bumpX, I.tcdh);		// IN:	normal_error.height

	S.base		= tbase(I.tcdh);				//	IN:  rgb.a
	S.normal	= Nu.wzy + (NuE.xyz - 1.0);	//	(Nu.wzyx - 0.5) + (E-0.5)
	S.gloss		= Nu.x*Nu.x;					//	S.gloss = Nu.x*Nu.x;
	S.height	= NuE.z;
	//S.height	= 0;

#ifdef        USE_TDETAIL
#ifdef        USE_TDETAIL_BUMP


	S.gloss				= S.gloss * NDetail.x * 2.0;
	//S.normal			+= NDetail.wzy-0.5;
	S.normal			+= NDetail.wzy + NDetailX.xyz - 1.0; //	(Nu.wzyx - 0.5) + (E-0.5)


	S.base.rgb			= S.base.rgb * detail.rgb * 2.0;

//	S.base.rgb			= float3(1,0,0);
#else        //	USE_TDETAIL_BUMP
	float4 detail		= tex2D( s_detail, I.tcdbump);
	S.base.rgb			= S.base.rgb * detail.rgb * 2.0;
	S.gloss				= S.gloss * detail.w * 2.0;
#endif        //	USE_TDETAIL_BUMP
#endif

	return S;
)ESSL";
inline constexpr char post[]=R"ESSL(#if defined(USE_DISTORT) || defined(USE_MSAA)
#ifdef GBUFFER_OPTIMIZATION
	gbuffer_data gbd	= gbuffer_load_data(I.Tex0, I.HPos, iSample );
#else
	gbuffer_data gbd	= gbuffer_load_data(I.Tex0, iSample );
#endif
#endif

#ifdef 	USE_DISTORT
  	float 	depth 	= gbd.P.z;
#ifndef USE_MSAA
	float4 	distort	= tex2D		(s_distort, 	I.Tex0);
#else // USE_MSAA
	float4 	distort	= texelFetch( s_distort, int2( I.Tex0 * pos_decompression_params2.xy), int(iSample) );
#endif // USE_MSAA
	float2	offset	= (distort.xy-(127.0/255.0))*def_distort;  // fix newtral offset
	float2	center	= I.Tex0 + offset;

#ifdef GBUFFER_OPTIMIZATION
	gbuffer_data gbdx	= gbuffer_load_data_offset(I.Tex0, center, I.HPos, iSample );
#else
	gbuffer_data gbdx	= gbuffer_load_data_offset(I.Tex0, center, iSample);
#endif

	float 	depth_x	= gbdx.P.z;
	if ((depth_x+EPSDEPTH)<depth)	center	= I.Tex0;	// discard new sample
#else // USE_DISTORT
	float2	center 	= I.Tex0;
#endif
)ESSL";
inline constexpr char neutral[]=R"ESSL(float4 distort = tex2D(s_distort, I.Tex0);
float2 offset = (distort.xy-(127.0/255.0))*def_distort;
float2 center = I.Tex0 + offset;
// Both samples are identity when the actual coordinates are equal.
// s_position is a non-MSAA, single-level render target.
if(any(notEqual(center,I.Tex0))){
 float depth=textureLod(s_position,I.Tex0,0.0).z;
 float depth_x=textureLod(s_position,center,0.0).z;
 if ((depth_x+EPSDEPTH)<depth)center=I.Tex0;
}
)ESSL";
}
