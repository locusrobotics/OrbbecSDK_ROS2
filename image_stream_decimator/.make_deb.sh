#!/usr/bin/bash
set -e
rm -fr debian obj-x86_64-linux-gnu .obj-aarch64-linux-gnu
export DEBIAN_INC=1
export BUILDING_PACKAGE=1
bloom-generate rosdebian --os-name ubuntu --ros-distro $ROS_DISTRO -i ${DEBIAN_INC}.$(date +%Y%m%d.%H%M%S)
export DEB_BUILD_OPTIONS="parallel=$(nproc)"
fakeroot debian/rules binary
