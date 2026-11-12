pluginManagement { repositories { google(); mavenCentral(); gradlePluginPortal() } }
dependencyResolutionManagement {
    repositoriesMode.set(RepositoriesMode.FAIL_ON_PROJECT_REPOS)
    repositories { google(); mavenCentral() }
}
rootProject.name = "phantom-mobile"
include(":coreapi", ":config", ":data", ":sub", ":checks", ":auto", ":core", ":service", ":app")
