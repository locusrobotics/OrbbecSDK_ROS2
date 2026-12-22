#ifndef IMAGE_STREAM_DECIMATOR_IMAGE_STREAM_DECIMATOR_NODE_HPP
#define IMAGE_STREAM_DECIMATOR_IMAGE_STREAM_DECIMATOR_NODE_HPP

#include <chrono>
#include <image_transport/publisher.hpp>
#include <optional>
#include <rclcpp/rclcpp.hpp>
#include <sensor_msgs/msg/image.hpp>
#include <std_msgs/msg/string.hpp>

namespace image_stream_decimator
{
    class ImageStreamDecimator : public rclcpp::Node {
    public:
        ImageStreamDecimator();

    private:
        image_transport::Publisher frame_stream_pub_;

        rclcpp::Subscription<std_msgs::msg::String>::SharedPtr fa_active_streams_sub_;
        void fa_active_streams_callback(const std_msgs::msg::String::ConstSharedPtr& active_streams);

        rclcpp::Subscription<sensor_msgs::msg::Image>::SharedPtr frame_sub_;
        std::optional<std::chrono::steady_clock::time_point> last_frame_time_;
        void frame_callback(const sensor_msgs::msg::Image::ConstSharedPtr& image);

        double framerate_hz_;
        bool always_stream_;
        double resize_scale_;
        void start_streaming();
        void stop_streaming();
    };
}// namespace image_stream_decimator

#endif// IMAGE_STREAM_DECIMATOR_IMAGE_STREAM_DECIMATOR_NODE_HPP
