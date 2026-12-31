# Flutter adds this file to the release build by itself.
#
# Google's ad library brings WorkManager. That starts before the app does and
# creates its database by name. Its own rules keep the class but, since Android
# Gradle Plugin 9, not the constructor. Without these lines the release build
# crashes every time it is opened. Debug builds do not, so test a release build.
-keep class * extends androidx.room.RoomDatabase { <init>(); }
-keep class * extends androidx.work.InputMerger { <init>(); }
