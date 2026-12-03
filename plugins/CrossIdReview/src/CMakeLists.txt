INCLUDE_DIRECTORIES(
     .
     ${CMAKE_BINARY_DIR}/plugins/CrossIdReview/src
)
LINK_DIRECTORIES(${CMAKE_BINARY_DIR}/src)

SET(CrossIdReview_SRCS
     CrossIdReview.hpp
     CrossIdReview.cpp
     gui/CrossIdReviewDialog.hpp
     gui/CrossIdReviewDialog.cpp
)

SET(CrossIdReview_Qt_Libraries
     Qt${QT_VERSION_MAJOR}::Core
     Qt${QT_VERSION_MAJOR}::Gui
     Qt${QT_VERSION_MAJOR}::Widgets
     Qt${QT_VERSION_MAJOR}::OpenGL
)

ADD_LIBRARY(CrossIdReview-static STATIC ${CrossIdReview_SRCS})
SET_TARGET_PROPERTIES(CrossIdReview-static PROPERTIES OUTPUT_NAME "CrossIdReview")
TARGET_LINK_LIBRARIES(CrossIdReview-static ${StelMain} ${CrossIdReview_Qt_Libraries})
SET_TARGET_PROPERTIES(CrossIdReview-static PROPERTIES COMPILE_FLAGS "-DQT_STATICPLUGIN")
ADD_DEPENDENCIES(AllStaticPlugins CrossIdReview-static)
SET_TARGET_PROPERTIES(CrossIdReview-static PROPERTIES FOLDER "plugins/CrossIdReview")
