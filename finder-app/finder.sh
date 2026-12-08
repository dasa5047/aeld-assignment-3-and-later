#!/bin/sh
# ECEA 5305
# Assignment 1 : Bash Scripting Basics
# David Santos
# December 7, 2026
#
# The finder shell script is used to find the number of files in a directory and the number of matching lines in those files
#
#  Arguments
# filesdir : path to a directory
# searchstr : text string to search for in files
# 
#  Example invocation:
#  finder.sh /tmp/aesd/assignment1 linux
#
#  Error Messages (1 returned)
# "directory or search string not specified"
# "directory not found"
# 
#  
#  Result
#  "The number of files are X and the number of matching lines are Y" 
#   X is the number of files in the directory and all subdirectories
#   Y is the number of matching lines found in respective files
#   a matching line refers to a line which contains searchstr (and may also contain additional content).

# retrieve and validate input arguments
directory=$1
searchstr=$2

if [ $# -lt 2 ]
then
    echo "directory or search string not specified"
    exit 1
fi


# check if directory exists
if [ ! -d "$directory" ]
then
    echo "directory not found"
    exit 1
fi

# count the number of files in the directory and all subdirectories
file_count=$(find "$directory" -type f | wc -l)

# count the number of matching lines in the files
matching_lines_count=$(grep -r "$searchstr" "$directory" | wc -l)

# output the result
echo "The number of files are ${file_count} and the number of matching lines are ${matching_lines_count}"
