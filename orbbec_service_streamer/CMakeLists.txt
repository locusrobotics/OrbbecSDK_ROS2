
cmake_minimum_required(VERSION 3.5)
project(orbbec_service_streamer)

set(CMAKE_CXX_STANDARD 17)

find_package(ament_cmake REQUIRED)
find_package(rclcpp REQUIRED)
find_package(sensor_msgs REQUIRED)
find_package(std_msgs REQUIRED)
find_package(cv_bridge REQUIRED)
find_package(image_transport REQUIRED)
find_package(OpenCV REQUIRED)

include_directories(include)

add_executable(orbbec_service_streamer_node
    src/orbbec_service_streamer_node.cpp
)
target_link_libraries(orbbec_service_streamer_node
    rclcpp::rclcpp
    ${sensor_msgs_TARGETS}
    ${std_msgs_TARGETS}
    cv_bridge::cv_bridge
    image_transport::image_transport
    ${OpenCV_LIBRARIES}
)

install(TARGETS orbbec_service_streamer_node
    DESTINATION lib/${PROJECT_NAME}
)

install(DIRECTORY launch
    DESTINATION share/${PROJECT_NAME}
)

ament_package()
