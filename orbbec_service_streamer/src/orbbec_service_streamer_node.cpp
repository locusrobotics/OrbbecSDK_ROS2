#include "orbbec_service_streamer/orbbec_service_streamer_node.hpp"
#include <sstream>

namespace orbbec_camera_service_streamer
{
    using namespace std::chrono_literals;

    OrbbecCameraServiceStreamer::OrbbecCameraServiceStreamer() : Node("orbbec_camera_service_streamer_node")
    {
        auto framerate_hz_desc = rcl_interfaces::msg::ParameterDescriptor();
        framerate_hz_desc.description = "framerate to stream pick cameras at";
        framerate_hz_ = declare_parameter<double>("framerate_hz", 1.0, framerate_hz_desc);

        // Validate and clamp framerate_hz_ to a reasonable range
        if(framerate_hz_ <= 0.0) {
            RCLCPP_WARN(get_logger(), "framerate_hz must be positive, clamping to 1.0 Hz");
            framerate_hz_ = 1.0;
        }
        else if(framerate_hz_ > 60.0) {
            RCLCPP_WARN(get_logger(), "framerate_hz is too high, clamping to 60.0 Hz");
            framerate_hz_ = 60.0;
        }

        auto always_stream_orbbecs_desc = rcl_interfaces::msg::ParameterDescriptor();
        always_stream_orbbecs_desc.description = "Allows for always active camera streaming, instead of just when requested by FA";
        always_stream_orbbecs_ = declare_parameter<bool>("always_stream_orbbecs", false, always_stream_orbbecs_desc);

        frame_stream_pub_ = create_publisher<sensor_msgs::msg::Image>("output_topic", 1);
        frame_client_ = create_client<CameraTrigger>("input_service");
        stream_timer_ = create_wall_timer(
            std::chrono::milliseconds((int) (1000.0 / framerate_hz_)), [this]() { this->stream_timer_callback(); }, {},
            false);

        fa_active_streams_sub_ = create_subscription<std_msgs::msg::String>(
            "fa_active_streams", rclcpp::QoS(1), [this](const std_msgs::msg::String::ConstSharedPtr& active_streams) {
                fa_active_streams_callback(active_streams);
            });

        if(always_stream_orbbecs_) {
            stream_timer_->reset();
        }
    }

    void OrbbecCameraServiceStreamer::fa_active_streams_callback(
        const std_msgs::msg::String::ConstSharedPtr& active_streams)
    {
        const std::string this_topic = frame_stream_pub_->get_topic_name();

        bool this_stream_requested = false;
        std::string streamed_topic;

        std::istringstream ss(active_streams->data);
        while(std::getline(ss, streamed_topic)) {
            if(streamed_topic == this_topic) {
                this_stream_requested = true;
                break;
            }
        }

        if(this_stream_requested) {
            start_streaming();
        }
        else {
            stop_streaming();
        }
    }


    void OrbbecCameraServiceStreamer::start_streaming()
    {
        RCLCPP_INFO(get_logger(), "Started streaming");
        const bool stream_active = !stream_timer_->is_canceled();
        if(stream_active) {
            return;
        }
        stream_timer_->reset();
    }

    void OrbbecCameraServiceStreamer::stop_streaming()
    {
        if(always_stream_orbbecs_) { return; }
        RCLCPP_INFO(get_logger(), "Stopped streaming");
        stream_timer_->cancel();
    }

    void OrbbecCameraServiceStreamer::stream_timer_callback()
    {
        if(!frame_client_->service_is_ready()) {
            RCLCPP_INFO_THROTTLE(get_logger(), *get_clock(), 10000, "Frame server not ready");
            return;
        }

        if(frame_client_->prune_pending_requests() > 0) {
            RCLCPP_WARN_THROTTLE(get_logger(), *get_clock(), 5000, "Frame server did not respond on time");
        }

        const auto frame_request = std::make_shared<CameraTrigger::Request>();
        frame_client_->async_send_request(frame_request, [this](rclcpp::Client<CameraTrigger>::SharedFuture future) {
            const auto response = future.get();
            if(!response->success) {
                RCLCPP_WARN_STREAM_THROTTLE(get_logger(), *get_clock(), 5000,
                                            "Frame request returned failure: " << response->message);
                return;
            }
            frame_stream_pub_->publish(response->rgb_image);
        });
    }
}// namespace orbbec_camera_service_streamer

int main(int argc, char* argv[])
{
    rclcpp::init(argc, argv);
    rclcpp::spin(std::make_shared<orbbec_camera_service_streamer::OrbbecCameraServiceStreamer>());
    rclcpp::shutdown();
    return 0;
}
