// The ground, and anything else whose colour is in its vertices: the colour (sRGB, as the core writes it) times the
// renderer's tint, lit by the engine. The engine's own vertex_color.shader with a roughness of its own: that one is
// always 0, a mirror finish, and earth and stone are matte.
import sbox.surface.v1;

public struct PolyBrickVertexPaint
{
	public float4 Color : COLOR0;
}

[Features( FeatureSet.Sbox ), VertexLayout( VertexLayout.Standard ), Stream( Stream.Color )]
public struct PolyBrickVertex : ISurface
{
	typealias Varyings = PolyBrickVertexPaint;

	[Group( "Color", 10, 20 ), Color] float3 ColorTint = float3( 1, 1, 1 );
	[Group( "Roughness" ), Range( 0, 1 )] float Roughness = 0.9;
	[Group( "Metalness" ), Range( 0, 1 )] float Metalness;
	[Group( "Fog", 300 )] bool FogEnabled = true;

	/// Interpolate in linear colour space.
	public void Vertex( inout WorldVertexInput v, inout Varyings values )
	{
		values.Color.rgb = SrgbGammaToLinear( values.Color.rgb );
	}

	public void Evaluate( SurfaceInput<Varyings> i, inout SurfaceOutput o )
	{
		o.Albedo = i.Varyings.Color.rgb * ColorTint * i.VertexTint.rgb;
		o.Opacity = i.VertexTint.a;
		o.Roughness = Roughness;
		o.Metalness = Metalness;
	}
}
