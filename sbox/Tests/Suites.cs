// The suites this run knows (each translated C++ suite adds itself here) and the reference printouts.
static partial class Checks {
	static partial void AddSuitesImpl(List<(string, Action)> suites) {
		suites.Add(("core", CoreTests.Run));
		suites.Add(("parts", PartsTests.Run));
		suites.Add(("scene", SceneTests.Run));
		suites.Add(("command", CommandTests.Run));
		suites.Add(("world", WorldTests.Run));
		suites.Add(("life", LifeTests.Run));
		suites.Add(("vessel", VesselTests.Run));
		suites.Add(("survival", SurvivalTests.Run));
		suites.Add(("placer", PlacerTests.Run));
		suites.Add(("client", ClientTests.Run));
	}
	static partial void RefImpl(string[] args, ref int rc) {
		rc = Reference.Run(args);
	}
}
