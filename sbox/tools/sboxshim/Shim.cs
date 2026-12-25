// A stand-in for the few parts of s&box's interface that Code/Game uses, so the game side can be type-checked here
// (s&box itself only runs on the owner's machine). Every member was copied from the engine's own source: the same
// names, namespaces, parameter types and defaults. Bodies do nothing. Add a member here only after finding it there.
#pragma warning disable CS0067, CS0649, CS0414, CS8618
using System;
using System.Collections.Generic;

// ---------------------------------------------------------------- global namespace (Sandbox.System/Math, Graphics)
public struct Vector2 {
	public float x { get; set; }
	public float y { get; set; }
	public Vector2(float x, float y) { this.x = x; this.y = y; }
	public readonly float Length => MathF.Sqrt(x * x + y * y);
	public static Vector2 operator -(Vector2 a, Vector2 b) => new(a.x - b.x, a.y - b.y);
	public static Vector2 operator +(Vector2 a, Vector2 b) => new(a.x + b.x, a.y + b.y);
	public static Vector2 operator *(Vector2 a, float f) => new(a.x * f, a.y * f);
}
public struct Vector3 {
	public float x { get; set; }
	public float y { get; set; }
	public float z { get; set; }
	public Vector3(float x, float y, float z) { this.x = x; this.y = y; this.z = z; }
	public readonly float Length => MathF.Sqrt(x * x + y * y + z * z);
	public readonly Vector3 Normal => Length > 0 ? this / Length : this;
	public static Vector3 Cross(in Vector3 a, in Vector3 b) => new(a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x);
	public static float Dot(in Vector3 a, in Vector3 b) => a.x * b.x + a.y * b.y + a.z * b.z;
	public static readonly Vector3 Forward = new(1, 0, 0), Left = new(0, 1, 0), Up = new(0, 0, 1), Zero = new(0, 0, 0);
	public static Vector3 operator +(Vector3 a, Vector3 b) => new(a.x + b.x, a.y + b.y, a.z + b.z);
	public static Vector3 operator -(Vector3 a, Vector3 b) => new(a.x - b.x, a.y - b.y, a.z - b.z);
	public static Vector3 operator -(Vector3 a) => new(-a.x, -a.y, -a.z);
	public static Vector3 operator *(Vector3 a, float f) => new(a.x * f, a.y * f, a.z * f);
	public static Vector3 operator *(float f, Vector3 a) => new(a.x * f, a.y * f, a.z * f);
	public static Vector3 operator /(Vector3 a, float f) => new(a.x / f, a.y / f, a.z / f);
}
public struct Vector4 {
	public float x, y, z, w;
	public Vector4(float x, float y, float z, float w) { this.x = x; this.y = y; this.z = z; this.w = w; }
}
// Sandbox.System/Graphics/Color32.cs
public struct Color32 {
	public byte r, g, b, a;
	public Color32(byte r, byte g, byte b, byte a = 255) { this.r = r; this.g = g; this.b = b; this.a = a; }
	public static readonly Color32 White = new(255, 255, 255);
}
public struct Rotation {
	public static Rotation From(float pitch, float yaw, float roll) => default;
	public static Rotation LookAt(Vector3 forward, Vector3 up) => default;
	public static Rotation LookAt(Vector3 forward) => default;
	public static Rotation FromYaw(float yaw) => default;
	public readonly Rotation Inverse => default;
	public readonly Vector3 Forward => default;
	public readonly Vector3 Left => default;
	public readonly Vector3 Up => default;
	public static Vector3 operator *(Rotation f, Vector3 c) => c;
	public static Rotation operator *(Rotation a, Rotation b) => a;
}
public struct Color {
	public float r, g, b, a;
	public Color(float r, float g, float b, float a = 1) { this.r = r; this.g = g; this.b = b; this.a = a; }
	public static readonly Color White = new(1, 1, 1);
	public static Color Lerp(in Color a, in Color b, float frac, bool clamped = true) => a;
	public static Color FromBytes(int r, int g, int b, int a = 255) => new(r / 255f, g / 255f, b / 255f, a / 255f);
	public static Color? Parse(string value) => null;
	public static readonly Color Gray = new(0.5f, 0.5f, 0.5f);
	public readonly Color WithAlpha(float alpha) => new(r, g, b, alpha);
	public readonly Color Darken(float fraction) => new(r * (1 - fraction), g * (1 - fraction), b * (1 - fraction), a);
}
public struct Ray {
	public Vector3 Position { get; set; }
	public Vector3 Forward { get; set; }
}
public struct BBox {
	public Vector3 Mins, Maxs;
	public BBox(Vector3 mins, Vector3 maxs) { Mins = mins; Maxs = maxs; }
}
public struct Transform { }
public class TitleAttribute : Attribute { public string Value { get; set; } public TitleAttribute(string value) { Value = value; } }

namespace Sandbox.Diagnostics {
	public class Logger {
		public void Warning(FormattableString message) { }
		public void Info(FormattableString message) { }
	}
}
namespace Sandbox.Internal {
	public static class GlobalGameNamespace {
		public static Sandbox.Diagnostics.Logger Log { get; internal set; } = new();
	}
}

namespace Sandbox {
	public struct Sphere { public Vector3 Center; public float Radius; public Sphere(Vector3 center, float radius) { Center = center; Radius = radius; } }
	[Flags] public enum MouseButtons { None = 0, Left = 1, Right = 2, Middle = 4, Back = 8, Forward = 16 }
	public enum MouseVisibility { Auto, Visible, Hidden }

	public static class Mouse {
		public static Vector2 Position { get; set; }
		public static MouseVisibility Visibility { get; set; } = MouseVisibility.Auto;
	}
	public static class Screen {
		public static Vector2 Size => default;
		public static float Width => Size.x;
		public static float Height => Size.y;
	}
	public static class Time { public static float Delta { get; set; } }
	// Attributes/Property.cs
	[AttributeUsage(AttributeTargets.Property | AttributeTargets.Field | AttributeTargets.Event | AttributeTargets.Method)]
	public class PropertyAttribute : Attribute { public PropertyAttribute() { } }
	// Application.cs
	public static class Application { public static bool IsFocused => false; }
	// Game/Game/Game.cs
	public static partial class Game {
		public static void TakeScreenshot() { }
		public static void Close() { }
	}
	public static partial class Input {
		public static Vector2 MouseDelta { get; set; }
		public static Vector2 MouseWheel { get; set; }
		public static bool EscapePressed { get; set; }
		public static bool Down(string action, bool complainOnMissing = true) => false;
		public static bool Pressed(string action) => false;
		public static bool Released(string action) => false;
		public static string GetButtonOrigin(string name, bool ignoreController = false) => null;
		public static class Keyboard {
			public static bool Down(string keyName) => false;
			public static bool Pressed(string keyName) => false;
			public static bool Released(string keyName) => false;
		}
	}

	public class BaseFileSystem {
		public IEnumerable<string> FindDirectory(string folder, string pattern = "*", bool recursive = false) => null;
		public IEnumerable<string> FindFile(string folder, string pattern = "*", bool recursive = false) => null;
		public void DeleteDirectory(string folder, bool recursive = false) { }
		public void DeleteFile(string path) { }
		public void CreateDirectory(string folder) { }
		public bool FileExists(string path) => false;
		public bool DirectoryExists(string path) => false;
		public string GetFullPath(string path) => null;
		public void WriteAllText(string path, string contents) { }
		public void WriteAllBytes(string path, byte[] contents) { }
		public string ReadAllText(string path) => null;
		public Span<byte> ReadAllBytes(string path) => default;
	}
	public static class FileSystem { public static BaseFileSystem Data => null; public static BaseFileSystem Mounted => null; }

	public class Material {
		public static Material Load(string filename) => null;
		public static Material Create(string materialName, string shader, bool anonymous = true) => null;
		public static Material FromShader(string path) => null;
		public Material CreateCopy(string name = null) => new Material();
		public bool Set(string param, float value) => true;
		public bool Set(string param, Texture texture) => true;
		public bool Set(string param, Color value) => true;
	}
	public partial class Texture {
		public static Texture Load(string path_or_url, bool warnOnMissing = true) => null;
		public static Texture LoadFromFileSystem(string filepath, BaseFileSystem filesystem, bool warnOnMissing = true) => null;
	}
	public struct Vertex {
		public Vector3 Position;
		public Color32 Color;
		public Vector3 Normal;
		public Vector4 TexCoord0, TexCoord1, Tangent;
		public Vertex(in Vector3 position, in Vector3 normal, in Vector3 tangent, in Vector4 texCoord0) { Position = position; Normal = normal; Tangent = default; TexCoord0 = texCoord0; TexCoord1 = default; Color = Color32.White; }
	}
	public class Mesh {
		public Mesh(Material material = null) { }
		public BBox Bounds { get; set; }
		public void CreateVertexBuffer<T>(int vertexCount, List<T> data) where T : unmanaged { }
		public void CreateIndexBuffer(int indexCount, List<int> data) { }
	}
	public class Model { public static ModelBuilder Builder => new(); }
	public class ModelBuilder {
		public ModelBuilder AddMesh(Mesh mesh) => this;
		public Model Create() => null;
	}

	public class Scene : GameObject { public CameraComponent Camera { get; set; } public Scene() : base(null, true, "Scene") { } }
	public class DebugOverlaySystem {
		public static readonly DebugOverlaySystem Stub = new();   // (stand-in only: what the checks count)
		public static int lines;
		public void Line(Vector3 from, Vector3 to, Color color = new Color(), float duration = 0, Transform transform = default, bool overlay = false) { lines++; }
		public void Sphere(Sphere sphere, Color color = new Color(), float duration = 0, Transform transform = default, bool overlay = false) { }
	}
	public class ComponentList {
		public T Get<T>(bool includeDisabled = false) => default;
	}
	public class GameObject {
		public GameObject(GameObject parent, bool enabled = true, string name = null) { }
		public bool Enabled { get; set; }
		public Vector3 LocalPosition { get; set; }
		public Rotation LocalRotation { get; set; }
		public Vector3 LocalScale { get; set; }
		public Vector3 WorldPosition { get; set; }
		public Rotation WorldRotation { get; set; }
		public ComponentList Components { get; private set; }
		public DebugOverlaySystem DebugOverlay => DebugOverlaySystem.Stub;
		public T AddComponent<T>(bool startEnabled = true) where T : Component, new() => new T();
		public T GetComponent<T>(bool includeDisabled = false) => default;
		public void Destroy() { }
	}
	public abstract class Component {
		public GameObject GameObject { get; internal set; }
		public Scene Scene { get; internal set; }
		public ComponentList Components => GameObject?.Components;
		public DebugOverlaySystem DebugOverlay => GameObject?.DebugOverlay ?? DebugOverlaySystem.Stub;
		public Vector3 WorldPosition { get; set; }
		public Rotation WorldRotation { get; set; }
		protected virtual void OnAwake() { }
		protected virtual void OnStart() { }
		protected virtual void OnUpdate() { }
		protected virtual void OnDestroy() { }
	}
	public class ModelRenderer : Component {
		public Model Model { get; set; } public Color Tint { get; set; } public Material MaterialOverride { get; set; }
		public ShadowRenderType RenderType { get; set; }
		public enum ShadowRenderType { On, Off, ShadowsOnly }
	}
	public class CameraComponent : Component {
		public enum Axis { Horizontal, Vertical }
		public Axis FovAxis { get; set; } = Axis.Horizontal;
		public Color BackgroundColor { get; set; }
		public float FieldOfView { get; set; } = 60;
		public float ZNear { get; set; } = 10;
		public float ZFar { get; set; } = 10000;
		public Ray ScreenPixelToRay(Vector2 pixelPosition) => default;
		public Vector2 PointToScreenPixels(in Vector3 worldPosition) => default;
		public Vector2 PointToScreenPixels(Vector3 worldPosition, out bool isBehind) { isBehind = false; return default; }
	}
	public class AmbientLight : Component { public Color Color { get; set; } }
	public abstract class Light : Component { public Color LightColor { get; set; } public bool Shadows { get; set; } }
	public class DirectionalLight : Light { }
	public class PointLight : Light { public float Radius { get; set; } }
	// sound (Resources/Sound/SoundFile.cs, Systems/Audio/Sound.Play.cs, SoundHandle.cs)
	public partial class SoundFile {
		public struct PcmOptions { public int Channels { get; set; } public uint Rate { get; set; } public int Bits { get; set; } public bool Loop { get; set; } }
		public static SoundFile Load(string filename) => null;
		public static SoundFile FromPcm(string filename, Span<byte> data, PcmOptions? pcmOptions = null) => null;
	}
	public partial class SoundHandle { public float Volume { get; set; } public float Pitch { get; set; } public float SpacialBlend { get; set; } public bool IsPlaying => false; public void Stop(float fadeTime = 0) { } }
	public static partial class Sound { public static SoundHandle PlayFile(SoundFile soundFile, float volume = 1, float pitch = 1, float delay = 0, float fadeInTime = 0) => null; }
	public class ScreenPanel : Component { public UI.Panel GetPanel() => null; }
}

namespace Sandbox.UI {
	public struct StyleSheetCollection { public void Parse(string stylesheet, bool inheritVariables = true) { } }
	public class MousePanelEvent {
		public MouseButtons MouseButton { get; set; }
		public void StopPropagation() { }
	}
	public class Panel {
		public Panel() { }
		public Panel(Panel parent) : this() { }
		public Panel(Panel parent, string classnames) : this(parent) { }
		public Panel Parent { get; set; }
		public StyleSheetCollection StyleSheet;
		public PanelStyle Style { get; private set; }
		public bool HasHovered => false;
		public bool HasFocus => false;
		public bool HasActive => false;
		public string Tooltip { get; set; }
		public bool AcceptsFocus { get; set; }
		public bool Focus() => false;
		public bool Blur() => false;
		public IEnumerable<Panel> Children => null;
		public int ChildrenCount => 0;
		public virtual void Delete(bool immediate = false) { }
		public void SortChildren(Func<Panel, int> sorter) { }
		public void AddEventListener(string eventName, Action action) { }
		protected virtual void OnMouseMove(MousePanelEvent e) { }
		public T AddChild<T>(T p) where T : Panel => p;
		public void DeleteChildren(bool immediate = false) { }
		public void AddClass(string classname) { }
		public void SetClass(string classname, bool active) { }
		public bool HasClass(string classname) => false;
		public virtual void Tick() { }
		public virtual void OnMouseWheel(Vector2 value) { }
		protected virtual void OnMouseDown(MousePanelEvent e) { }
		protected virtual void OnMouseUp(MousePanelEvent e) { }
	}
	public abstract partial class BaseStyles {
		public Color? BackgroundColor { get; set; } public Texture BackgroundImage { get; set; } public Color? BackgroundTint { get; set; }
		public Length? Width { get; set; } public Length? Height { get; set; } public Color? FontColor { get; set; } public float? Opacity { get; set; }
	}
	public partial class Styles : BaseStyles { }
	public sealed class PanelStyle : Styles { }
	// Sandbox.System/Math/Length.cs
	public struct Length {
		public static Length? Pixels(float pixels) => new Length();
		public static Length? Percent(float percent) => new Length();
	}
	public class Label : Panel {
		public Label() { }
		public Label(string text, string classname = null) : this() { }
		public virtual string Text { get; set; }
	}
	public class Button : Panel {
		public Button() { }
		public Button(string text, Action action = default) : this() { }
		public string Text { get; set; }
	}
	public class BaseControl : Panel { }
	public class TextEntry : BaseControl {
		public TextEntry() { }
		public string Text { get; set; }
		public bool Multiline { get; set; }
		public string Placeholder { get; set; }
	}
	public static class InputFocus { public static Panel Current { get; } }
}
