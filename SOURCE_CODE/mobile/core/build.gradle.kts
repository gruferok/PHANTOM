plugins {
    alias(libs.plugins.android.library)
}

// The Go core (app.phantom.core.phantomcore.*), wrapped so every module takes
// it from here. The .aar is built by core/server/mobile/phantomcore/build.ps1
// into mobile/app/libs (not in git).
android {
    namespace = "app.phantom.core"
    compileSdk = 36

    defaultConfig {
        minSdk = 26
    }
}

dependencies {
    api(files("../app/libs/phantomcore.aar"))
}
