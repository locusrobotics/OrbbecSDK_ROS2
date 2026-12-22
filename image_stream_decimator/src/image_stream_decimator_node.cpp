#include "image_stream_decimator/image_stream_decimator_node.hpp"

#include <algorithm>
#include <cv_bridge/cv_bridge.hpp>
#include <image_transport/image_transport.hpp>
#include <opencv2/imgproc.hpp>
#include <sstream>

namespace image_stream_decimator
{
    ImageStreamDecimator::ImageStreamDecimator() : Node("image_stream_decimator")
    {
        auto framerate_hz_desc = rcl_interfaces::msg::ParameterDescriptor();
        framerate_hz_desc.description = "framerate to stream images at";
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

        auto always_stream_desc = rcl_interfaces::msg::ParameterDescriptor();
        always_stream_desc.description = "Allows for always active image streaming, instead of just when requested by FA";
        always_stream_ = declare_parameter<bool>("always_stream", false, always_stream_desc);

        auto resize_scale_desc = rcl_interfaces::msg::ParameterDescriptor();
        resize_scale_desc.description = "Scale factor applied to frames before compression and publish";
        resize_scale_ = declare_parameter<double>("resize_scale", 0.5, resize_scale_desc);
        if(resize_scale_ <= 0.0 || resize_scale_ > 1.0) {
            RCLCPP_WARN(get_logger(), "resize_scale must be in (0, 1], clamping to 0.5");
            resize_scale_ = 0.5;
        }

        auto jpeg_quality_desc = rcl_interfaces::msg::ParameterDescriptor();
        jpeg_quality_desc.description = "JPEG quality in range [1, 100] used for compressed output";
        int jpeg_quality = declare_parameter<int>("jpeg_quality", 75, jpeg_quality_desc);
        if(jpeg_quality < 1 || jpeg_quality > 100) {
            RCLCPP_WARN(get_logger(), "jpeg_quality must be in [1, 100], clamping to 75");
            jpeg_quality = 75;
        }

        const auto base_topic = get_node_topics_interface()->resolve_topic_name("output_topic");
        auto parameter_base = base_topic.substr(std::string(get_namespace()).size());
        if(!parameter_base.empty() && parameter_base.front() == '/') {
            parameter_base.erase(0, 1);
        }
        std::replace(parameter_base.begin(), parameter_base.end(), '/', '.');

        rcl_interfaces::msg::ParameterDescriptor transport_quality_desc;
        rcl_interfaces::msg::IntegerRange quality_range;
        quality_range.from_value = 1;
        quality_range.to_value = 100;
        quality_range.step = 1;
        transport_quality_desc.integer_range.push_back(quality_range);
        declare_parameter<int>(parameter_base + ".compressed.jpeg_quality", jpeg_quality, transport_quality_desc);
        frame_stream_pub_ = image_transport::create_publisher(
#ifdef IMAGE_STREAM_DECIMATOR_USES_REQUIRED_INTERFACES
            image_transport::RequiredInterfaces(*this),
#else
            this,
#endif
            "output_topic",
#ifdef IMAGE_STREAM_DECIMATOR_USES_REQUIRED_INTERFACES
            rclcpp::QoS(1)
#else
            rclcpp::QoS(1).get_rmw_qos_profile()
#endif
            );

        fa_active_streams_sub_ = create_subscription<std_msgs::msg::String>(
            "fa_active_streams", rclcpp::QoS(1), [this](const std_msgs::msg::String::ConstSharedPtr& active_streams) {
                fa_active_streams_callback(active_streams);
            });

        if(always_stream_) {
            start_streaming();
        }
    }

    void ImageStreamDecimator::fa_active_streams_callback(
        const std_msgs::msg::String::ConstSharedPtr& active_streams)
    {
        const std::string this_topic =
            get_node_topics_interface()->resolve_topic_name(frame_stream_pub_.getTopic() + "/compressed");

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


    void ImageStreamDecimator::start_streaming()
    {
        if(frame_sub_) {
            return;
        }
        frame_sub_ = create_subscription<sensor_msgs::msg::Image>(
            "color/image_raw", rclcpp::SensorDataQoS().keep_last(1),
            [this](const sensor_msgs::msg::Image::ConstSharedPtr& image) { frame_callback(image); });
        RCLCPP_INFO(get_logger(), "Subscribed to image topic %s", frame_sub_->get_topic_name());
    }

    void ImageStreamDecimator::stop_streaming()
    {
        if(always_stream_) { return; }
        if(frame_sub_) {
            RCLCPP_INFO(get_logger(), "Unsubscribed from image topic %s", frame_sub_->get_topic_name());
            frame_sub_.reset();
            last_frame_time_.reset();
        }
    }

    void ImageStreamDecimator::frame_callback(const sensor_msgs::msg::Image::ConstSharedPtr& image)
    {
        if(frame_stream_pub_.getNumSubscribers() == 0) {
            return;
        }

        const auto now = std::chrono::steady_clock::now();
        if(last_frame_time_ && now - *last_frame_time_ < std::chrono::duration<double>(1.0 / framerate_hz_)) {
            return;
        }
        last_frame_time_ = now;
        sensor_msgs::msg::Image::SharedPtr resized_msg;
        try {
            const auto cv_image = cv_bridge::toCvShare(image);
            cv::Mat resized_image;
            cv::resize(cv_image->image, resized_image, cv::Size(), resize_scale_, resize_scale_, cv::INTER_AREA);
            resized_msg = cv_bridge::CvImage(image->header, image->encoding, resized_image).toImageMsg();
        }
        catch(const cv_bridge::Exception& ex) {
            RCLCPP_WARN_STREAM_THROTTLE(get_logger(), *get_clock(), 5000,
                                        "Failed to convert image: " << ex.what());
            return;
        }
        catch(const cv::Exception& ex) {
            RCLCPP_WARN_STREAM_THROTTLE(get_logger(), *get_clock(), 5000,
                                        "Failed to process image: " << ex.what());
            return;
        }
        frame_stream_pub_.publish(resized_msg);
    }
}// namespace image_stream_decimator

int main(int argc, char* argv[])
{
    rclcpp::init(argc, argv);
    rclcpp::spin(std::make_shared<image_stream_decimator::ImageStreamDecimator>());
    rclcpp::shutdown();
    return 0;
}
