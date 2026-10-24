plugins {
    alias(libs.plugins.kotlin.jvm)
    alias(libs.plugins.kotlin.serialization)
    id("java-test-fixtures")
}

kotlin { jvmToolchain(21) }

dependencies {
    implementation(libs.serialization.json)
    testFixturesImplementation(libs.serialization.json)
    testImplementation(libs.junit)
    testImplementation(libs.coroutines.core)
}
