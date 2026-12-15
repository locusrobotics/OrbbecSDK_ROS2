# Copyright (C) 2026, Locus Robotics. All rights reserved.
# Unauthorized copying of this file, via any medium, is strictly prohibited
# Proprietary and confidential

from typing import cast

import sys

import cv2
import numpy as np
import rclpy
from rclpy.node import Node
from cv_bridge import CvBridge
from sensor_msgs.msg import CameraInfo, Image
from orbbec_camera_msgs.srv import CameraTrigger


def format_stamp(stamp) -> str:
    return f'{stamp.sec}.{stamp.nanosec:09d}'


def print_image_info(label: str, img: Image) -> None:
    print(f'--- {label} ---')
    print(f'  stamp:      {format_stamp(img.header.stamp)}')
    print(f'  frame_id:   {img.header.frame_id}')
    print(f'  size:       {img.width}x{img.height}')
    print(f'  encoding:   {img.encoding}')
    print(f'  step:       {img.step}')
    print(f'  bigendian:  {img.is_bigendian}')
    print(f'  data bytes: {len(img.data)}')


def print_camera_info(label: str, info: CameraInfo) -> None:
    print(f'--- {label} ---')
    print(f'  stamp:            {format_stamp(info.header.stamp)}')
    print(f'  frame_id:         {info.header.frame_id}')
    print(f'  size:             {info.width}x{info.height}')
    print(f'  distortion_model: {info.distortion_model}')
    print(f'  d: {list(info.d)}')
    print(f'  k: {list(info.k)}')
    print(f'  r: {list(info.r)}')
    print(f'  p: {list(info.p)}')
    print(f'  binning:          {info.binning_x}x{info.binning_y}')
    roi = info.roi
    print(
        f'  roi:              x={roi.x_offset} y={roi.y_offset} '
        f'w={roi.width} h={roi.height} rectify={roi.do_rectify}'
    )


def print_depth_stats(depth: np.ndarray) -> None:
    valid = depth > 0
    print('--- depth statistics ---')
    print(f'  valid pixels: {int(valid.sum())}/{depth.size}')
    if valid.any():
        print(f'  min:  {int(depth[valid].min())}')
        print(f'  max:  {int(depth[valid].max())}')
        print(f'  mean: {float(depth[valid].mean()):.1f}')


def colorize_depth(depth: np.ndarray) -> np.ndarray:
    valid = depth > 0
    disp = np.zeros(depth.shape, dtype=np.uint8)
    if valid.any():
        # Percentile normalization keeps outliers from washing out the image
        lo, hi = np.percentile(depth[valid], [1, 99])
        if hi <= lo:
            hi = lo + 1
        clipped = np.clip(depth.astype(np.float32), lo, hi)
        disp = ((clipped - lo) / (hi - lo) * 255).astype(np.uint8)
    colored = cv2.applyColorMap(disp, cv2.COLORMAP_JET)
    colored[~valid] = 0
    return colored


class OrbbecTriggerOnce(Node):
    def __init__(self):
        super().__init__('orbbec_trigger_once')
        self.declare_parameter('camera_name', rclpy.Parameter.Type.STRING)
        self.camera_name = cast(str, self.get_parameter('camera_name').value)
        self.client = self.create_client(
            CameraTrigger, self.camera_name + '/send_service_trigger'
        )

    def trigger(self):
        if not self.client.wait_for_service(timeout_sec=5.0):
            self.get_logger().error('Trigger service not available')
            return None
        future = self.client.call_async(CameraTrigger.Request())
        rclpy.spin_until_future_complete(self, future, timeout_sec=10.0)
        if not future.done():
            self.get_logger().error('Trigger service call timed out')
            return None
        return future.result()


def main(args=None):
    rclpy.init(args=args)
    node = OrbbecTriggerOnce()

    response = node.trigger()
    node.destroy_node()
    rclpy.shutdown()

    if response is None:
        sys.exit(1)

    print(f'success: {response.success}')
    print(f'message: {response.message}')
    if not response.success:
        sys.exit(1)

    print_image_info('rgb image', response.rgb_image)
    print_camera_info('rgb camera info', response.rgb_camera_info)
    print_image_info('depth image', response.depth_image)
    print_camera_info('depth camera info', response.depth_camera_info)

    bridge = CvBridge()
    color = bridge.imgmsg_to_cv2(response.rgb_image, desired_encoding='bgr8')
    depth = bridge.imgmsg_to_cv2(response.depth_image)
    print_depth_stats(depth)

    try:
        cv2.imshow('color', color)
        cv2.imshow('depth', colorize_depth(depth))
        print('press any key in an image window to exit', flush=True)
        cv2.waitKey(0)
        cv2.destroyAllWindows()
    except cv2.error as e:
        print(f'image display unavailable ({e}), console dump only')


if __name__ == '__main__':
    main()
