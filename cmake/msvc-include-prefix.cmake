# The installed compiler has zh-CN UI resources. Its UTF-8 include messages
# are decoded incorrectly by CMake 3.31's automatic prefix detection here.
# This override affects Ninja's dependency-log parsing only.
if(MSVC)
  set(CMAKE_CL_SHOWINCLUDES_PREFIX "注意: 包含文件:  ")
  set(CMAKE_C_CL_SHOWINCLUDES_PREFIX "${CMAKE_CL_SHOWINCLUDES_PREFIX}")
  set(CMAKE_CXX_CL_SHOWINCLUDES_PREFIX "${CMAKE_CL_SHOWINCLUDES_PREFIX}")
endif()
