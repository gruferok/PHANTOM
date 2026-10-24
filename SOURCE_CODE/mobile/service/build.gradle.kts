plugins {
    alias(libs.plugins.android.library)
    alias(libs.plugins.kotlin.android)
}

android {
    namespace = "app.phantom.service"
    compileSdk = 36

    defaultConfig {
        minSdk = 26
        testInstrumentationRunner = "androidx.test.runner.AndroidJUnitRunner"
    }

    compileOptions {
        sourceCompatibility = JavaVersion.VERSION_21
        targetCompatibility = JavaVersion.VERSION_21
    }
}

kotlin { jvmToolchain(21) }

dependencies {
    api(project(":core"))
    implementation(project(":coreapi"))
    implementation(project(":config"))
    implementation(project(":data"))
    implementation(project(":sub"))
    implementation(project(":checks"))
    implementation(project(":auto"))
    implementation(libs.okhttp)
    implementation(libs.coroutines.core)
    implementation(libs.room.runtime)
    implementation(libs.serialization.json)
    implementation(libs.coroutines.android)
    // FileProvider for LogExporter.zip()'s content:// Uri (spec 11, "Поделиться логом").
    implementation(libs.androidx.core.ktx)

    testImplementation(libs.junit)
    testImplementation(libs.coroutines.test)
    testImplementation(libs.okhttp.mockwebserver)

    androidTestImplementation(libs.androidx.test.runner)
    androidTestImplementation(libs.androidx.test.ext)
    androidTestImplementation(libs.coroutines.test)
}
