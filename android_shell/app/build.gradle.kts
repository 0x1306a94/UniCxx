plugins {
    alias(libs.plugins.android.application)
    alias(libs.plugins.kotlin.compose)
}

android {
    namespace = "io.libunicxx.android_shell"
    compileSdk {
        version = release(rootProject.ext["compileSdkVersion"].toString().toInt())
    }

    // Defaults to the sample keystore. Override via -P, ~/.gradle/gradle.properties,
    // or ORG_GRADLE_PROJECT_<key> environment variables.
    fun signingValue(key: String, fallback: String) =
        findProperty("unicxx.signing.$key")?.toString() ?: fallback

    signingConfigs {
        create("release") {
            storeFile = file(signingValue("storeFile", "../UniCxxSample.jks"))
            storePassword = signingValue("storePassword", "123456")
            keyAlias = signingValue("keyAlias", "key0")
            keyPassword = signingValue("keyPassword", "123456")
        }
    }

    defaultConfig {
        applicationId = "io.libunicxx.android_shell"
        minSdk = rootProject.ext["minSdk"].toString().toInt()
        targetSdk = rootProject.ext["targetSdk"].toString().toInt()
        versionCode = rootProject.ext["versionCode"].toString().toInt()
        versionName = rootProject.ext["versionName"].toString()

        testInstrumentationRunner = "androidx.test.runner.AndroidJUnitRunner"
    }

    buildTypes {
        debug {
            isJniDebuggable = true
            ndk {
                debugSymbolLevel = "full"
            }
        }

        release {
            signingConfig = signingConfigs.getByName("release")
            optimization {
                enable = true
                packageScope = setOf("androidx.**", "kotlin.**", "kotlinx.**")
            }
        }
    }
    compileOptions {
        sourceCompatibility = JavaVersion.VERSION_11
        targetCompatibility = JavaVersion.VERSION_11
    }
    buildFeatures {
        compose = true
    }
}

dependencies {
    implementation(platform(libs.androidx.compose.bom))
    implementation(libs.androidx.activity.compose)
    implementation(libs.androidx.compose.material3)
    implementation(libs.androidx.compose.ui)
    implementation(libs.androidx.compose.ui.graphics)
    implementation(libs.androidx.compose.ui.tooling.preview)
    implementation(libs.androidx.core.ktx)
    implementation(libs.androidx.lifecycle.runtime.ktx)
    testImplementation(libs.junit)
    androidTestImplementation(platform(libs.androidx.compose.bom))
    androidTestImplementation(libs.androidx.compose.ui.test.junit4)
    androidTestImplementation(libs.androidx.espresso.core)
    androidTestImplementation(libs.androidx.junit)
    debugImplementation(libs.androidx.compose.ui.test.manifest)
    debugImplementation(libs.androidx.compose.ui.tooling)

    implementation(project(":libunicxx"))
    implementation(libs.okhttp)
}