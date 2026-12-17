#ifndef ORBBEC_SERVICE_STREAMER_ORBBEC_SERVICE_STREAMER_NODE_HPP
#define ORBBEC_SERVICE_STREAMER_ORBBEC_SERVICE_STREAMER_NODE_HPP

#include <chrono>
#include <optional>
#include <orbbec_camera_msgs/srv/camera_trigger.hpp>
#include <rclcpp/rclcpp.hpp>
#include <sensor_msgs/msg/compressed_image.hpp>
#include <sensor_msgs/msg/image.hpp>
#include <std_msgs/msg/string.hpp>

namespace orbbec_camera_service_streamer
{
    using CameraTrigger = orbbec_camera_msgs::srv::CameraTrigger;
    class OrbbecCameraServiceStreamer : public rclcpp::Node {
    public:
        OrbbecCameraServiceStreamer();

    private:
        rclcpp::Client<CameraTrigger>::SharedPtr frame_client_;
        std::shared_ptr<rclcpp::Publisher<sensor_msgs::msg::CompressedImage>> frame_stream_pub_;

        rclcpp::Subscription<std_msgs::msg::String>::SharedPtr fa_active_streams_sub_;
        void fa_active_streams_callback(const std_msgs::msg::String::ConstSharedPtr& active_streams);

        rclcpp::Subscription<sensor_msgs::msg::Image>::SharedPtr frame_sub_;
        std::optional<std::chrono::steady_clock::time_point> last_frame_time_;
        void frame_callback(const sensor_msgs::msg::Image::ConstSharedPtr& image);

        double framerate_hz_;
        bool always_stream_orbbecs_;
        double resize_scale_;
        int jpeg_quality_;
        /**
     * @brief controls publishing frames to the stream
     *
     */
        rclcpp::TimerBase::SharedPtr stream_timer_;
        /**
     * @brief requests an image from the camera service and publishes it to the stream
     *
     */
        void stream_timer_callback();

        void start_streaming();
        void stop_streaming();
    };
}// namespace orbbec_camera_service_streamer

#endif// ORBBEC_SERVICE_STREAMER_ORBBEC_SERVICE_STREAMER_NODE_HPP
