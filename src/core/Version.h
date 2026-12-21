// The version of Leaf Core, in one place: the app, the exe properties (res/app.rc) and the release
// check in build.ps1 all read it from here. Betas are X.Y.Z-beta.N; a stable version has no suffix.
#ifndef LC_REPO
#define LC_VERSION_NUM 0,9,0,1          // the last number is N for a beta, 0 for a stable version
#ifndef LC_VERSION                      // build.ps1 -TestVersion overrides it for the updater tests
#define LC_VERSION "0.9.0-beta.1"
#endif
#define LC_REPO "Nazekoso/Leaf-Core"     // GitHub repository whose Releases the app updates from
#endif
