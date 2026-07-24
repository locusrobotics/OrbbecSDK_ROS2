#include "orbbec_service_limiter/orbbec_service_limiter_node.hpp"

#include <gtest/gtest.h>
#include <rclcpp/executors/multi_threaded_executor.hpp>

#include <atomic>
#include <chrono>
#include <memory>
#include <thread>
#include <vector>

namespace
{
    using namespace std::chrono_literals;
    using CameraTrigger = orbbec_camera_msgs::srv::CameraTrigger;

    enum class FrameTimestampMode
    {
        Valid,
        Zero,
        Future,
        Stale,
    };

    constexpr auto kProductionMaxImageAge = 150ms;
    constexpr auto kProductionServiceTimeout = 500ms;
    constexpr auto kInsideCacheWindow = 75ms;
    constexpr auto kOutsideCacheWindow = 225ms;

    class OrbbecServiceLimiterTest : public ::testing::Test {
    protected:
        void SetUp() override
        {
            if(!rclcpp::ok()) {
                rclcpp::init(0, nullptr);
            }

            upstream_node_ = std::make_shared<rclcpp::Node>("mock_camera_service");
            upstream_service_ = upstream_node_->create_service<CameraTrigger>(
                "input_service", [this](const CameraTrigger::Request::SharedPtr,
                                        CameraTrigger::Response::SharedPtr response) {
                    ++upstream_call_count_;
                    std::this_thread::sleep_for(std::chrono::milliseconds(upstream_delay_ms_.load()));
                    const int frame_id = next_frame_id_.fetch_add(1) + 1;
                    response->success = true;
                    response->message = "mock frame";
                    response->rgb_image.data = {static_cast<uint8_t>(frame_id)};
                    const auto current_time = upstream_node_->now();
                    switch(frame_timestamp_mode_.load()) {
                        case FrameTimestampMode::Valid:
                            response->rgb_image.header.stamp = current_time;
                            break;
                        case FrameTimestampMode::Future:
                            response->rgb_image.header.stamp = current_time + rclcpp::Duration::from_seconds(1.0);
                            break;
                        case FrameTimestampMode::Stale:
                            response->rgb_image.header.stamp = current_time - rclcpp::Duration::from_seconds(1.0);
                            break;
                        case FrameTimestampMode::Zero:
                            break;
                    }
                });

            rclcpp::NodeOptions limiter_options;
            limiter_options.append_parameter_override("max_image_age_s", kProductionMaxImageAge.count() / 1000.0);
            limiter_options.append_parameter_override("service_timeout_s", kProductionServiceTimeout.count() / 1000.0);
            limiter_node_ = std::make_shared<orbbec_service_limiter::OrbbecServiceLimiterNode>(limiter_options);

            regular_client_node_ = std::make_shared<rclcpp::Node>("regular_image_requester");
            periodic_client_node_ = std::make_shared<rclcpp::Node>("periodic_image_requester");
            regular_client_ = regular_client_node_->create_client<CameraTrigger>("output_service");
            periodic_client_ = periodic_client_node_->create_client<CameraTrigger>("output_service");

            executor_ = std::make_unique<rclcpp::executors::MultiThreadedExecutor>(
                rclcpp::ExecutorOptions(), 2);
            executor_->add_node(upstream_node_);
            executor_->add_node(limiter_node_);
            limiter_node_->add_service_callback_group(*executor_);
            executor_->add_node(regular_client_node_);
            executor_->add_node(periodic_client_node_);
            spin_thread_ = std::thread([this]() { executor_->spin(); });

            ASSERT_TRUE(regular_client_->wait_for_service(1s));
            ASSERT_TRUE(periodic_client_->wait_for_service(1s));
        }

        void TearDown() override
        {
            if(executor_) {
                executor_->cancel();
            }
            if(spin_thread_.joinable()) {
                spin_thread_.join();
            }

            regular_client_.reset();
            periodic_client_.reset();
            upstream_service_.reset();
            regular_client_node_.reset();
            periodic_client_node_.reset();
            limiter_node_.reset();
            upstream_node_.reset();
            executor_.reset();
        }

        std::shared_ptr<rclcpp::Node> upstream_node_;
        rclcpp::Service<CameraTrigger>::SharedPtr upstream_service_;
        std::shared_ptr<orbbec_service_limiter::OrbbecServiceLimiterNode> limiter_node_;
        std::shared_ptr<rclcpp::Node> regular_client_node_;
        std::shared_ptr<rclcpp::Node> periodic_client_node_;
        rclcpp::Client<CameraTrigger>::SharedPtr regular_client_;
        rclcpp::Client<CameraTrigger>::SharedPtr periodic_client_;
        std::unique_ptr<rclcpp::executors::MultiThreadedExecutor> executor_;
        std::thread spin_thread_;
        std::atomic<int> upstream_call_count_{0};
        std::atomic<int> next_frame_id_{0};
        std::atomic<int> upstream_delay_ms_{20};
        std::atomic<FrameTimestampMode> frame_timestamp_mode_{FrameTimestampMode::Valid};

        rclcpp::Client<CameraTrigger>::SharedFuture send_request(
            const rclcpp::Client<CameraTrigger>::SharedPtr& client)
        {
            auto request = client->async_send_request(std::make_shared<CameraTrigger::Request>());
            return request.future.share();
        }

        CameraTrigger::Response::SharedPtr wait_for_response(
            const rclcpp::Client<CameraTrigger>::SharedFuture& response_future)
        {
            EXPECT_EQ(response_future.wait_for(1s), std::future_status::ready);
            return response_future.get();
        }
    };

    TEST_F(OrbbecServiceLimiterTest, ConcurrentRequestsFromTwoSourcesShareOneUpstreamImage)
    {
        std::vector<rclcpp::Client<CameraTrigger>::SharedFuture> responses;
        for(int index = 0; index < 4; ++index) {
            const auto& client = index % 2 == 0 ? regular_client_ : periodic_client_;
            responses.push_back(send_request(client));
        }

        int shared_frame_id = 0;
        for(auto& response_future : responses) {
            const auto response = wait_for_response(response_future);
            ASSERT_TRUE(response->success) << response->message;
            ASSERT_EQ(response->rgb_image.data.size(), 1U);
            if(shared_frame_id == 0) {
                shared_frame_id = response->rgb_image.data.front();
            }
            EXPECT_EQ(response->rgb_image.data.front(), shared_frame_id);
        }

        EXPECT_EQ(upstream_call_count_.load(), 1);
    }

    TEST_F(OrbbecServiceLimiterTest, PeriodicCallerReusesRecentRegularImage)
    {
        const auto regular_response = wait_for_response(send_request(regular_client_));
        ASSERT_TRUE(regular_response->success);

        std::this_thread::sleep_for(kInsideCacheWindow);
        const auto periodic_response = wait_for_response(send_request(periodic_client_));

        ASSERT_TRUE(periodic_response->success);
        ASSERT_EQ(regular_response->rgb_image.data.size(), 1U);
        ASSERT_EQ(periodic_response->rgb_image.data.size(), 1U);
        EXPECT_EQ(periodic_response->rgb_image.data.front(), regular_response->rgb_image.data.front());
        EXPECT_EQ(upstream_call_count_.load(), 1);
    }

    TEST_F(OrbbecServiceLimiterTest, PeriodicCallerRefreshesOutsideCacheWindow)
    {
        const auto regular_response = wait_for_response(send_request(regular_client_));
        ASSERT_TRUE(regular_response->success);

        std::this_thread::sleep_for(kOutsideCacheWindow);
        const auto periodic_response = wait_for_response(send_request(periodic_client_));

        ASSERT_TRUE(periodic_response->success);
        ASSERT_EQ(regular_response->rgb_image.data.size(), 1U);
        ASSERT_EQ(periodic_response->rgb_image.data.size(), 1U);
        EXPECT_NE(periodic_response->rgb_image.data.front(), regular_response->rgb_image.data.front());
        EXPECT_EQ(upstream_call_count_.load(), 2);
    }

    TEST_F(OrbbecServiceLimiterTest, InvalidCameraTimestampsAreNotReused)
    {
        const std::vector<FrameTimestampMode> invalid_timestamp_modes = {
            FrameTimestampMode::Zero,
            FrameTimestampMode::Future,
            FrameTimestampMode::Stale,
        };

        for(const auto timestamp_mode : invalid_timestamp_modes) {
            frame_timestamp_mode_.store(timestamp_mode);
            const int call_count_before = upstream_call_count_.load();
            for(int index = 0; index < 2; ++index) {
                const auto& client = index == 0 ? regular_client_ : periodic_client_;
                EXPECT_TRUE(wait_for_response(send_request(client))->success);
            }
            EXPECT_EQ(upstream_call_count_.load(), call_count_before + 2);
        }
    }

    TEST_F(OrbbecServiceLimiterTest, LateResponseDoesNotReplaceSuccessfulRetryImage)
    {
        upstream_delay_ms_.store(600);
        const auto timed_out_response = wait_for_response(send_request(regular_client_));
        ASSERT_FALSE(timed_out_response->success);

        upstream_delay_ms_.store(20);
        const auto retry_response = wait_for_response(send_request(periodic_client_));
        ASSERT_TRUE(retry_response->success);
        ASSERT_EQ(retry_response->rgb_image.data.size(), 1U);
        EXPECT_EQ(retry_response->rgb_image.data.front(), 2U);
        EXPECT_EQ(upstream_call_count_.load(), 2);
    }
}// namespace
