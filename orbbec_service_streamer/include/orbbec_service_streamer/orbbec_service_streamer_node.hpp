#ifndef ORBBEC_SERVICE_STREAMER_ORBBEC_SERVICE_STREAMER_NODE_HPP
#define ORBBEC_SERVICE_STREAMER_ORBBEC_SERVICE_STREAMER_NODE_HPP

#include <chrono>
#include <image_transport/publisher.hpp>
#include <optional>
#include <rclcpp/rclcpp.hpp>
#include <sensor_msgs/msg/image.hpp>
#include <std_msgs/msg/string.hpp>

namespace orbbec_camera_service_streamer
{
    class OrbbecCameraServiceStreamer : public rclcpp::Node {
    public:
        OrbbecCameraServiceStreamer();

    private:
        image_transport::Publisher frame_stream_pub_;

        rclcpp::Subscription<std_msgs::msg::String>::SharedPtr fa_active_streams_sub_;
        void fa_active_streams_callback(const std_msgs::msg::String::ConstSharedPtr& active_streams);

        rclcpp::Subscription<sensor_msgs::msg::Image>::SharedPtr frame_sub_;
        std::optional<std::chrono::steady_clock::time_point> last_frame_time_;
        void frame_callback(const sensor_msgs::msg::Image::ConstSharedPtr& image);

        double framerate_hz_;
        bool always_stream_orbbecs_;
        double resize_scale_;
        void start_streaming();
        void stop_streaming();
    };
}// namespace orbbec_camera_service_streamer

#endif// ORBBEC_SERVICE_STREAMER_ORBBEC_SERVICE_STREAMER_NODE_HPP
