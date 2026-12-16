# fpvcam_vcamtest: makes, feeds and reads the virtual camera without the radio.
# SPDX-License-Identifier: GPL-2.0-only
add_executable(fpvcam_vcamtest vcamtest.cpp ../app/video_out.cpp)
target_link_libraries(fpvcam_vcamtest PRIVATE WindowsApp mfplat mf mfreadwrite mfuuid mfsensorgroup winmm ole32 advapi32 gdi32 user32)
