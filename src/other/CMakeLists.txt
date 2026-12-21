add_library(${PROJECT_NAME}.Other STATIC
        Other.cpp
        Utility.hpp
        BinaryReader.hpp
)
set_target_properties(${PROJECT_NAME}.Other PROPERTIES LINKER_LANGUAGE CXX)
