if(TARGET meshoptimizer)
  return()
endif()

include(FetchContent)

FetchContent_Declare(meshoptimizer
  URL https://codeload.github.com/zeux/meshoptimizer/tar.gz/refs/tags/v0.25
  URL_HASH SHA256=68b2fef4e4eaad98e00c657c1e7f8982a7176e61dd7efdeaec67a025b8519be9
  DOWNLOAD_EXTRACT_TIMESTAMP TRUE)

set(MESHOPT_INSTALL OFF)
FetchContent_MakeAvailable(meshoptimizer)
