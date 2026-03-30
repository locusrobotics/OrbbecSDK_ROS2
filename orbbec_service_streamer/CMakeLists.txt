
cmake_minimum_required(VERSION 3.5)
project(orbbec_service_streamer)

set(CMAKE_CXX_STANDARD 17)

find_package(orbbec_camera_msgs REQUIRED)
find_package(rclcpp REQUIRED)
find_package(sensor_msgs REQUIRED)
find_package(std_srvs REQUIRED)
find_package(cv_bridge REQUIRED)
find_package(OpenCV REQUIRED)

include_directories(include)

add_executable(orbbec_service_streamer_node
    src/orbbec_service_streamer_node.cpp
)
ament_target_dependencies(orbbec_service_streamer_node
    orbbec_camera_msgs
    rclcpp
    sensor_msgs
    std_srvs
    cv_bridge
)
target_link_libraries(orbbec_service_streamer_node ${OpenCV_LIBRARIES})

add_executable(orbbec_service_limiter_node
    src/orbbec_service_limiter_node.cpp
)
ament_target_dependencies(orbbec_service_limiter_node
    orbbec_camera_msgs
    rclcpp
)

install(TARGETS orbbec_service_limiter_node orbbec_service_streamer_node
    DESTINATION lib/${PROJECT_NAME}
)

install(DIRECTORY launch
    DESTINATION share/${PROJECT_NAME}
)

ament_package()
