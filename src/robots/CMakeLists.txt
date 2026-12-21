#
# Install the robot descriptions, for bzzc --robot
#
install(
  DIRECTORY .
  DESTINATION share/buzz/robots
  FILES_MATCHING PATTERN "*.bzi")
