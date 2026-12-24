plugins {
    alias(libs.plugins.android.library)
}

android {
    namespace = "io.libunicxx"
    ndkVersion = rootProject.ext["ndkVersion"].toString()

    packaging {
        jniLibs.useLegacyPackaging = true
    }

    compileSdk {
        version = release(rootProject.ext["compileSdkVersion"].toString().toInt())
    }

    defaultConfig {
        minSdk = rootProject.ext["minSdk"].toString().toInt()
        consumerProguardFiles("consumer-rules.keep")

        testInstrumentationRunner = "androidx.test.runner.AndroidJUnitRunner"
        externalNativeBuild {
            cmake {
                arguments("-DANDROID_STL=c++_static")
                cppFlags("")
            }
        }
    }

    sourceSets {
        getByName("main") {
            kotlin.directories.add("src/main/generated/java")
        }
    }

    externalNativeBuild {
        cmake {
            path("../../targets/mobile/CMakeLists.txt")
            version = "3.22.1"
        }
    }
    compileOptions {
        sourceCompatibility = JavaVersion.VERSION_11
        targetCompatibility = JavaVersion.VERSION_11
    }
}

dependencies {
    implementation(libs.androidx.appcompat)
    implementation(libs.androidx.core.ktx)
    implementation(libs.material)
    testImplementation(libs.junit)
    androidTestImplementation(libs.androidx.espresso.core)
    androidTestImplementation(libs.androidx.junit)
}