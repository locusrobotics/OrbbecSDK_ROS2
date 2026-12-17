
cmake_minimum_required(VERSION 3.5)
project(orbbec_service_streamer)

set(CMAKE_CXX_STANDARD 17)

find_package(ament_cmake REQUIRED)
find_package(orbbec_camera_msgs REQUIRED)
find_package(rclcpp REQUIRED)
find_package(sensor_msgs REQUIRED)
find_package(std_msgs REQUIRED)
find_package(cv_bridge REQUIRED)
find_package(OpenCV REQUIRED)

include_directories(include)

add_executable(orbbec_service_streamer_node
    src/orbbec_service_streamer_node.cpp
)
target_link_libraries(orbbec_service_streamer_node
    rclcpp::rclcpp
    ${orbbec_camera_msgs_TARGETS}
    ${sensor_msgs_TARGETS}
    ${std_msgs_TARGETS}
    cv_bridge::cv_bridge
    ${OpenCV_LIBRARIES}
)

add_library(orbbec_service_limiter
    src/orbbec_service_limiter_node.cpp
)
ament_target_dependencies(orbbec_service_limiter
    orbbec_camera_msgs
    rclcpp
)
target_include_directories(orbbec_service_limiter PUBLIC include)

add_executable(orbbec_service_limiter_node
    src/orbbec_service_limiter_main.cpp
)
ament_target_dependencies(orbbec_service_limiter_node
    orbbec_camera_msgs
    rclcpp
)
target_link_libraries(orbbec_service_limiter_node orbbec_service_limiter)

if(BUILD_TESTING)
    find_package(ament_cmake_gtest REQUIRED)

    ament_add_gtest(orbbec_service_limiter_test
        test/orbbec_service_limiter_test.cpp
    )
    target_link_libraries(orbbec_service_limiter_test orbbec_service_limiter)
    ament_target_dependencies(orbbec_service_limiter_test
        orbbec_camera_msgs
        rclcpp
    )
endif()

install(TARGETS orbbec_service_limiter_node orbbec_service_streamer_node
    DESTINATION lib/${PROJECT_NAME}
)

install(DIRECTORY launch
    DESTINATION share/${PROJECT_NAME}
)

ament_package()
