plugins {
    alias(libs.plugins.kotlin.jvm)
    alias(libs.plugins.kotlin.serialization)
}

kotlin { jvmToolchain(21) }

dependencies {
    api(project(":coreapi"))
    implementation(libs.serialization.json)
    testImplementation(libs.junit)
}
