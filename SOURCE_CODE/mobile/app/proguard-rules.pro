# R8 rules for the release build (minify + resource shrinking, see build.gradle.kts).
# Libraries bring their own consumer rules (Room, CameraX, kotlinx.serialization, coroutines,
# OkHttp, DataStore); this file only covers what is specific to this app.

# The Go core (gomobile bind): Go calls back into these classes over JNI by name, and the
# generated Java side is looked up reflectively by the Seq runtime — keep all of it as is.
-keep class go.** { *; }
-keep class app.phantom.core.** { *; }
-dontwarn go.**

# Our enums keep their constant names: some are persisted or matched by name
# (CoreKind, AppsMode, FieldMode, BundleFieldMode, Verdict), and a renamed constant would turn a
# stored value into garbage after an update.
-keepclassmembers enum app.phantom.** { <fields>; }

# Readable stack traces in bug reports ("Поделиться журналом"): keep file names and line numbers.
-keepattributes SourceFile,LineNumberTable
-renamesourcefileattribute SourceFile

# Compile-only annotations some libraries reference but never ship.
-dontwarn com.google.errorprone.annotations.**
-dontwarn javax.annotation.**
-dontwarn org.jspecify.annotations.**
