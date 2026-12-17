#include "orbbec_service_streamer/orbbec_service_streamer_node.hpp"

#include <cv_bridge/cv_bridge.hpp>
#include <opencv2/imgcodecs.hpp>
#include <opencv2/imgproc.hpp>
#include <sstream>

namespace orbbec_camera_service_streamer
{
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

        auto resize_scale_desc = rcl_interfaces::msg::ParameterDescriptor();
        resize_scale_desc.description = "Scale factor applied to frames before compression and publish";
        resize_scale_ = declare_parameter<double>("resize_scale", 0.5, resize_scale_desc);
        if(resize_scale_ <= 0.0 || resize_scale_ > 1.0) {
            RCLCPP_WARN(get_logger(), "resize_scale must be in (0, 1], clamping to 0.5");
            resize_scale_ = 0.5;
        }

        auto jpeg_quality_desc = rcl_interfaces::msg::ParameterDescriptor();
        jpeg_quality_desc.description = "JPEG quality in range [1, 100] used for compressed output";
        jpeg_quality_ = declare_parameter<int>("jpeg_quality", 75, jpeg_quality_desc);
        if(jpeg_quality_ < 1 || jpeg_quality_ > 100) {
            RCLCPP_WARN(get_logger(), "jpeg_quality must be in [1, 100], clamping to 75");
            jpeg_quality_ = 75;
        }

        frame_stream_pub_ = create_publisher<sensor_msgs::msg::CompressedImage>("output_topic", 1);
        frame_client_ = create_client<CameraTrigger>("input_service");
        stream_timer_ = create_wall_timer(
            std::chrono::milliseconds((int) (1000.0 / framerate_hz_)), [this]() { this->stream_timer_callback(); }, {},
            false);

        fa_active_streams_sub_ = create_subscription<std_msgs::msg::String>(
            "fa_active_streams", rclcpp::QoS(1), [this](const std_msgs::msg::String::ConstSharedPtr& active_streams) {
                fa_active_streams_callback(active_streams);
            });

        if(always_stream_orbbecs_) {
            start_streaming();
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
        if(!frame_sub_) {
            frame_sub_ = create_subscription<sensor_msgs::msg::Image>(
                "color/image_raw", rclcpp::SensorDataQoS().keep_last(1),
                [this](const sensor_msgs::msg::Image::ConstSharedPtr& image) { frame_callback(image); });
            RCLCPP_INFO(get_logger(), "Subscribed to image topic %s", frame_sub_->get_topic_name());
        }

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
        if(frame_sub_) {
            RCLCPP_INFO(get_logger(), "Unsubscribed from image topic %s", frame_sub_->get_topic_name());
            frame_sub_.reset();
            last_frame_time_.reset();
        }
    }

    void OrbbecCameraServiceStreamer::frame_callback(const sensor_msgs::msg::Image::ConstSharedPtr& image)
    {
        const auto now = std::chrono::steady_clock::now();
        if(last_frame_time_ && now - *last_frame_time_ < std::chrono::duration<double>(1.0 / framerate_hz_)) {
            return;
        }
        last_frame_time_ = now;
        RCLCPP_INFO(get_logger(), "Selected frame %s at %d.%09u (not published yet)",
                    image->header.frame_id.c_str(), image->header.stamp.sec, image->header.stamp.nanosec);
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
            try {
                const auto response = future.get();
                if(!response->success) {
                    RCLCPP_WARN_STREAM_THROTTLE(get_logger(), *get_clock(), 5000,
                                                "Frame request returned failure: " << response->message);
                    return;
                }

                auto image_msg = std::make_shared<sensor_msgs::msg::Image>(response->rgb_image);
                auto cv_image = cv_bridge::toCvCopy(image_msg, image_msg->encoding);

                cv::Mat resized_image;
                cv::resize(cv_image->image, resized_image, cv::Size(), resize_scale_, resize_scale_, cv::INTER_AREA);

                sensor_msgs::msg::CompressedImage compressed_msg;
                compressed_msg.header = image_msg->header;
                compressed_msg.format = "jpeg";
                const std::vector<int> compression_params = {cv::IMWRITE_JPEG_QUALITY, jpeg_quality_};
                if(!cv::imencode(".jpg", resized_image, compressed_msg.data, compression_params)) {
                    RCLCPP_WARN_THROTTLE(get_logger(), *get_clock(), 5000, "Failed to JPEG-encode image");
                    return;
                }

                frame_stream_pub_->publish(compressed_msg);
            }
            catch(const std::exception& ex) {
                RCLCPP_WARN_STREAM_THROTTLE(get_logger(), *get_clock(), 5000,
                                            "Failed to process frame request response: " << ex.what());
            }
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
