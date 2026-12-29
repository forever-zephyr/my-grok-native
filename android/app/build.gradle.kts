import java.security.MessageDigest

plugins {
    id("com.android.application") version "8.10.1"
    id("org.jetbrains.kotlin.android") version "2.1.21"
    id("org.jetbrains.kotlin.plugin.compose") version "2.1.21"
}

android {
    namespace = "dev.mygrok.nativeapp"
    compileSdk = 36
    compileOptions {
        sourceCompatibility = JavaVersion.VERSION_17
        targetCompatibility = JavaVersion.VERSION_17
    }
    ndkVersion = "28.2.13676358"
    defaultConfig {
        applicationId = "dev.mygrok.nativeapp"
        manifestPlaceholders["appLabel"] = "My Grok Native"
        minSdk = 26
        targetSdk = 36
        val release = rootProject.file("../VERSION").readText().trim()
        val parts = release.split('.').map(String::toInt)
        require(parts.size == 3 && parts.all { it in 0..999 })
        versionName = release
        versionCode = parts[0] * 1000000 + parts[1] * 1000 + parts[2]
        testInstrumentationRunner = "androidx.test.runner.AndroidJUnitRunner"
        ndk { abiFilters += providers.gradleProperty("abi").orElse("arm64-v8a").get() }
        externalNativeBuild.cmake {
            arguments += listOf("-DANDROID_STL=c++_static", "-DCMAKE_BUILD_TYPE=MinSizeRel")
            targets += "client"
        }
    }
    // Preserve the upstream bytes so CI can verify the packaged UI helper against its AAR.
    packaging { jniLibs.keepDebugSymbols += "**/libandroidx.graphics.path.so" }
    buildFeatures { compose = true; buildConfig = true }
    externalNativeBuild {
        cmake {
            path = file("../../CMakeLists.txt")
            version = "3.22.1"
        }
    }
    sourceSets["main"].assets.srcDir("../../deps/notices")
    buildTypes {
        release {
            if (providers.gradleProperty("preview").isPresent) {
                signingConfig = signingConfigs.getByName("debug")
                if (providers.gradleProperty("devicePreview").isPresent) {
                    applicationIdSuffix = ".preview"
                    manifestPlaceholders["appLabel"] = "My Grok 预览"
                }
            }
            isMinifyEnabled = true
            isShrinkResources = true
            proguardFiles(getDefaultProguardFile("proguard-android-optimize.txt"), "keep.pro")
        }
    }
}
dependencies {
    implementation(platform("androidx.compose:compose-bom:2025.10.01"))
    androidTestImplementation(platform("androidx.compose:compose-bom:2025.10.01"))
    implementation("androidx.compose.material3:material3:1.5.0-alpha06")
    implementation("androidx.compose.foundation:foundation")
    implementation("androidx.activity:activity-compose:1.10.1")
    implementation("androidx.lifecycle:lifecycle-viewmodel-compose:2.9.2")
    androidTestImplementation("androidx.test.ext:junit:1.2.1")
    androidTestImplementation("androidx.test:runner:1.6.2")
    androidTestImplementation("androidx.compose.ui:ui-test-junit4")
    debugImplementation("androidx.compose.ui:ui-test-manifest")
}

// Capture actual release runtime artifacts, including transitive AARs and JARs.
// Local file dependencies or unresolved project substitutions must not disappear.
tasks.register("runtimeInventory") {
    val destination = layout.buildDirectory.file("reports/runtime.tsv")
    doLast {
        val runtime = configurations.getByName("releaseRuntimeClasspath")
        val modules = runtime.resolvedConfiguration.resolvedArtifacts
        val lines = modules.map { artifact ->
            val id = artifact.moduleVersion.id
            val checksum = MessageDigest.getInstance("SHA-256")
            artifact.file.inputStream().buffered().use { stream ->
                val buffer = ByteArray(65536)
                while (true) {
                    val size = stream.read(buffer)
                    if (size < 0) break
                    checksum.update(buffer,0,size)
                }
            }
            val hash = checksum.digest().joinToString("") { "%02x".format(it) }
            // Keep the exact resolved artifact available for CI's compatibility archive inspection.
            val archive = destination.get().asFile.parentFile.resolve("runtime/$hash")
            archive.parentFile.mkdirs()
            artifact.file.copyTo(archive, overwrite = true)
            listOf(id.group,id.name,id.version,artifact.file.name,hash).joinToString("\t")
        }.distinct().sorted()
        check(lines.isNotEmpty())
        check(runtime.files == modules.map { it.file }.toSet()) { "Untracked release dependency" }
        destination.get().asFile.apply {
            parentFile.mkdirs()
            writeText(lines.joinToString("\n",postfix="\n"))
        }
        lines.forEach { println("RUNTIME $it") }
    }
}
