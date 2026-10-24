plugins {
    alias(libs.plugins.android.application)
    alias(libs.plugins.kotlin.android)
    alias(libs.plugins.kotlin.compose)
    alias(libs.plugins.kotlin.serialization)
}

android {
    namespace = "app.phantom.mobile"
    compileSdk = 36

    defaultConfig {
        applicationId = "app.phantom.mobile"
        minSdk = 26
        targetSdk = 36
        versionCode = 1
        versionName = "1.0"
        testInstrumentationRunner = "androidx.test.runner.AndroidJUnitRunner"
        // ABIs are chosen by `splits.abi` below (AGP rejects ndk.abiFilters together with it).
    }

    buildTypes {
        release {
            // R8: strips unused code of Compose/CameraX/Room etc. and optimizes the rest — the APK
            // gets several times smaller and noticeably faster to start than an unminified one.
            isMinifyEnabled = true
            isShrinkResources = true
            proguardFiles(getDefaultProguardFile("proguard-android-optimize.txt"), "proguard-rules.pro")
        }
    }

    // One APK per CPU architecture next to the universal one: the Go core alone is tens of MB
    // per ABI, and a phone only ever needs its own (almost always arm64-v8a).
    splits {
        abi {
            isEnable = true
            reset()
            include("arm64-v8a", "armeabi-v7a", "x86_64")
            isUniversalApk = true
        }
    }

    compileOptions {
        sourceCompatibility = JavaVersion.VERSION_21
        targetCompatibility = JavaVersion.VERSION_21
    }

    buildFeatures {
        compose = true
    }

    // Compress native libraries in the APK (extracted on install): the Go core's libgojni.so is
    // ~65 MB stored, ~21 MB deflated, so the arm64 APK is ~25 MB instead of ~68 MB.
    packaging {
        jniLibs { useLegacyPackaging = true }
    }
}

kotlin {
    jvmToolchain(21)
    compilerOptions {
        // Material 3 bottom sheet / top app bar / segmented buttons and FlowRow are still marked
        // experimental; the whole UI is built on them, so opt in once here instead of per call site.
        optIn.addAll(
            "androidx.compose.material3.ExperimentalMaterial3Api",
            "androidx.compose.foundation.layout.ExperimentalLayoutApi",
        )
    }
}

dependencies {
    implementation(project(":coreapi"))
    implementation(project(":config"))
    implementation(project(":data"))
    implementation(project(":sub"))
    implementation(project(":checks"))
    implementation(project(":auto"))
    implementation(project(":service"))
    implementation(project(":core"))

    implementation(platform(libs.compose.bom))
    implementation(libs.compose.ui)
    implementation(libs.compose.material3)
    implementation(libs.activity.compose)
    implementation(libs.navigation.compose)
    implementation(libs.lifecycle.viewmodel.compose)
    implementation(libs.lifecycle.runtime.compose)
    implementation(libs.coroutines.android)
    implementation(libs.serialization.json)
    implementation(libs.okhttp)
    // PhantomDatabase's RoomDatabase supertype is only an `implementation` dep of :data.
    implementation(libs.room.runtime)
    // Task 14 (import screen): QR scanning.
    implementation(libs.zxing.core)
    implementation(libs.camerax.core)
    implementation(libs.camerax.camera2)
    implementation(libs.camerax.lifecycle)
    implementation(libs.camerax.view)
    debugImplementation(libs.compose.ui.tooling)
    debugImplementation(libs.compose.ui.test.manifest)

    testImplementation(libs.junit)
    testImplementation(libs.coroutines.test)
    testImplementation(testFixtures(project(":coreapi")))
    androidTestImplementation(platform(libs.compose.bom))
    androidTestImplementation(libs.compose.ui.test)
    androidTestImplementation(libs.androidx.test.runner)
    androidTestImplementation(libs.androidx.test.ext)
}
